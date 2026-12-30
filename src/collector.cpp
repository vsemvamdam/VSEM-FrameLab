#include "compat.hpp"
#include "system.hpp"
#include "PresentData/PresentMonTraceConsumer.hpp"
#include "PresentData/PresentMonTraceSession.hpp"
namespace lab {
struct Flow {
    uint64_t present = 0, screen = 0;
    unsigned alias = 0;
    bool gap = false;
};
struct PipeWriter {
    HANDLE pipe, parent;
    bool ok = true;
    ULONGLONG lastSample = 0;
    bool send(Packet &p) {
        DWORD written = 0;
        auto when = GetTickCount64();
        if (!lastSample || when - lastSample >= 750 || p.status == 2) {
            lastSample = when;
            p.collectorCpu = cpuTime(GetCurrentProcess());
            p.collectorBytes = rss(GetCurrentProcess());
        }
        for (int n = 0; n < 50 && ok; n++) {
            if (WriteFile(pipe, &p, sizeof p, &written, nullptr) && written == sizeof p) {
                p.n = p.ns = 0;
                return true;
            }
            if (WaitForSingleObject(parent, 10) != WAIT_TIMEOUT)
                break;
        }
        return ok = false;
    }
};
int collect(const Command &cmd, HANDLE pipe, HANDLE parent) {
    PipeWriter out{pipe, parent};
    Packet p;
    auto fail = [&](DWORD c) {
        p.error = c;
        out.send(p);
        return 1;
    };
    Handle target(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, cmd.pid));
    if (!peer(cmd.pid, target) || !cmd.birth || cmd.birth != birth(target) || GetProcessId(parent) == cmd.pid)
        return fail(ERROR_ACCESS_DENIED);
    auto system = make_unique<Sys>();
    auto pm = make_unique<PMTraceConsumer>(4096);
    pm->mTrackGPU = cmd.full;
    pm->mTrackDisplay = true;
    pm->mTrackFrameType = true;
    pm->mTrackInput = false;
    pm->mFilteredProcessIds = true;
    pm->AddTrackedProcessForFiltering(cmd.pid);
    pm->mDeferralTimeLimit = (uint64_t)(hz() * 2);
    PMTraceSession trace{};
    trace.mPMConsumer = pm.get();
    auto id = guid();
    if (id.empty())
        return fail(ERROR_INVALID_DATA);
    p.start = ticks();
    double scale = 1000 / hz();
    if (cmd.full)
        system->start(cmd.pid, p.start);
    auto rc = trace.Start(nullptr, (L"VSEM.Present." + id).c_str());
    if (rc)
        return fail(rc);
    atomic<bool> ended = false;
    thread consumer;
    try {
        consumer = thread([&ended, h = trace.mTraceHandle]() mutable {
            ProcessTrace(&h, 1, nullptr, nullptr);
            ended = true;
        });
    } catch (...) {
        trace.Stop();
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    }
    auto shutdown = [&]() {
        trace.Stop();
        if (consumer.joinable())
            consumer.join();
        system->stop();
    };
    try {
        vector<ProcessEvent> processes;
        vector<shared_ptr<PresentEvent>> events;
        map<uint64_t, Flow> streams;
        map<DWORD, unsigned> threads;
        deque<pair<uint64_t, bool>> focus;
        auto watch = [&]() {
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (focus.empty() || focus.back().second != (pid == cmd.pid))
                focus.emplace_back(ticks(), pid == cmd.pid);
            if (focus.size() > 1024)
                focus.pop_front();
        };
        auto alias = [&](DWORD t) {
            if (!t || threads.size() >= 65535)
                return 0u;
            return threads.emplace(t, unsigned(threads.size() + 1)).first->second;
        };
        auto drain = [&]() {
            processes.clear();
            events.clear();
            pm->DequeueProcessEvents(processes);
            pm->DequeuePresentEvents(events);
            for (auto &ev : events) {
                auto &v = *ev;
                if (v.ProcessId != cmd.pid || v.PresentStartTime < uint64_t(p.start))
                    continue;
                if (v.StartupDiscard) {
                    ++p.startup;
                    continue;
                }
                if (!streams.count(v.SwapChainAddress) && streams.size() >= 4096) {
                    p.error = ERROR_BUFFER_OVERFLOW;
                    break;
                }
                auto &flow = streams[v.SwapChainAddress];
                if (!flow.alias)
                    flow.alias = unsigned(streams.size());
                if (cmd.full)
                    system->track(v.ThreadId);
                if (v.IsLost || v.PresentFailed) {
                    flow.gap = true;
                    flow.screen = 0;
                    ++p.lost;
                    continue;
                }
                auto t = v.PresentStartTime, prev = flow.present;
                flow.present = t;
                Frame f;
                f.stream = flow.alias;
                f.thread = alias(v.ThreadId);
                f.mode = (unsigned)v.PresentMode;
                f.t = (t - p.start) * scale;
                if (v.FinalState == PresentResult::Discarded)
                    f.flags |= Dropped;
                if (v.Displayed.empty())
                    f.flags |= Unknown;
                for (auto [type, screen] : v.Displayed) {
                    if (type == FrameType::Repeated || type == FrameType::AMD_AFMF || type == FrameType::Intel_XEFG) {
                        if (v.Displayed.size() == 1)
                            f.flags |= type == FrameType::Repeated ? Repeat : Generated;
                        flow.screen = 0;
                        continue;
                    }
                    if (type != FrameType::Application)
                        f.flags |= Unknown;
                    if (flow.screen && screen > flow.screen)
                        f.shown = float((screen - flow.screen) * scale);
                    flow.screen = screen;
                }
                if (!prev || t <= prev)
                    continue;
                f.ms = (t - prev) * scale;
                auto entry = upper_bound(focus.begin(), focus.end(), make_pair(t, true));
                if (entry == focus.begin() || !(--entry)->second || entry->first > prev)
                    f.flags |= Hidden;
                if (flow.gap) {
                    f.flags |= Gap;
                    flow.gap = false;
                }
                if (v.GPUDuration) {
                    f.gpu = float(v.GPUDuration * scale);
                    p.coverage |= 1u << Gpu;
                }
                if (v.GPUStartTime >= t) {
                    f.queue = float((v.GPUStartTime - t) * scale);
                    p.coverage |= 1u << Queue;
                }
                p.frames[p.n++] = f;
                if (p.n == 128 && !out.send(p))
                    return;
            }
            Sys::Raw raw;
            while (system->pop(raw)) {
                raw.s.thread = alias(raw.tid);
                p.signals[p.ns++] = raw.s;
                if (p.ns == 128 && !out.send(p))
                    return;
            }
            p.kernel = system->error;
            p.coverage |= system->coverage.load();
        };
        watch();
        p.kernel = system->error;
        out.send(p);
        ULONGLONG sent = GetTickCount64(), checked = sent;
        unsigned prevLost = 0;
        while (out.ok && WaitForSingleObject(parent, 0) == WAIT_TIMEOUT &&
               WaitForSingleObject(target, 20) == WAIT_TIMEOUT) {
            DWORD n = 0, x = 0;
            if (ReadFile(pipe, &x, sizeof x, &n, nullptr)) {
                if (n != sizeof(x) || x != StopCode)
                    p.error = ERROR_INVALID_DATA;
                break;
            }
            if (GetLastError() != ERROR_NO_DATA)
                break;
            if (ended) {
                p.error = ERROR_BROKEN_PIPE;
                break;
            }
            watch();
            auto now = GetTickCount64();
            if (now - checked >= 1000) {
                unsigned total = losses(trace.mSessionHandle) + losses(system->session) + system->lost.load() +
                                 trace.malformed.load();
                {
                    lock_guard lock(pm->mPresentEventMutex);
                    total += pm->mNumOverflowedPresents;
                }
                if (total > prevLost) {
                    p.lost += total - prevLost;
                    for (auto &[_, f] : streams)
                        f.gap = true;
                    prevLost = total;
                }
                checked = now;
            }
            drain();
            if (p.error)
                break;
            if (now - sent >= 250 || p.n >= 80 || p.ns >= 80) {
                out.send(p);
                sent = now;
            }
            if ((ticks() - p.start) * scale > 21600000)
                break;
        }
        shutdown();
        drain();
        p.status = 2;
        auto lossesFinal = trace.mNumEventsLost + trace.mNumBuffersLost + system->lost.load() + trace.malformed.load() +
                           pm->mNumOverflowedPresents;
        if (lossesFinal > prevLost)
            p.lost += lossesFinal - prevLost;
        out.send(p);
    } catch (...) {
        shutdown();
        return fail(ERROR_INVALID_DATA);
    }
    return 0;
}
int entry(int argc, wchar_t **argv) {
    if (argc != 3)
        return 2;
    wstring id = argv[1], arg = argv[2];
    if (id.size() != 38 || id.find_first_not_of(L"{}0123456789abcdefABCDEF-") != wstring::npos || arg.empty() ||
        arg.size() > 10 || arg.find_first_not_of(L"0123456789") != wstring::npos)
        return 2;
    DWORD client = wcstoul(arg.c_str(), nullptr, 10);
    Handle parent(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, client));
    if (!peer(client, parent))
        return 3;
    wchar_t buf[32768];
    DWORD len = 32768;
    if (!QueryFullProcessImageNameW(parent, 0, buf, &len))
        return 3;
    auto dir = binary().parent_path();
    if (_wcsicmp(buf, (dir / L"VSEM-FrameLab.exe").c_str()) && _wcsicmp(buf, (dir / L"FrameLab-CLI.exe").c_str()))
        return 3;
    Handle pipe(CreateFileW(channel(id).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                            SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
    ULONG server = 0;
    DWORD flags = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
    if (!pipe.ok() || !GetNamedPipeServerProcessId(pipe, &server) || client != server ||
        !SetNamedPipeHandleState(pipe, &flags, nullptr, nullptr))
        return 3;
    DWORD got = 0;
    Command cmd;
    for (int i = 0; i < 500; i++) {
        if (ReadFile(pipe, &cmd, sizeof cmd, &got, nullptr))
            break;
        if (GetLastError() != ERROR_NO_DATA || WaitForSingleObject(parent, 10) != WAIT_TIMEOUT)
            return 3;
    }
    if (got != sizeof cmd || cmd.magic != Protocol || cmd.full > 1 || !cmd.pid)
        return 2;
    return collect(cmd, pipe, parent);
}
} // namespace lab
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args)
        return 2;
    int rc = 3;
    try {
        rc = lab::entry(count, args);
    } catch (...) {
    }
    LocalFree(args);
    return rc;
}
