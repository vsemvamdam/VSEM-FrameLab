#include "win.hpp"
#include "capture_buffer.hpp"
#include <tlhelp32.h>
#include <psapi.h>
#include <tdh.h>
#include <dxgi.h>
namespace lab {
vector<pair<DWORD, wstring>> targets(bool cs) {
    vector<pair<DWORD, wstring>> out;
    Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    DWORD me = GetCurrentProcessId(), session = 0;
    ProcessIdToSessionId(me, &session);
    if (snap.ok() && Process32FirstW(snap, &e))
        do {
            DWORD id = e.th32ProcessID, s = 0;
            if (!id || id == me || !ProcessIdToSessionId(id, &s) || s != session ||
                !_wcsicmp(e.szExeFile, L"VSEM-FrameLab.exe") || !_wcsnicmp(e.szExeFile, L"FrameLab-Collector", 18))
                continue;
            if (!cs || !_wcsicmp(e.szExeFile, L"cs2.exe"))
                out.emplace_back(id, e.szExeFile);
        } while (Process32NextW(snap, &e));
    sort(out.begin(), out.end(), [](auto &a, auto &b) { return _wcsicmp(a.second.c_str(), b.second.c_str()) < 0; });
    return out;
}
string errorText(unsigned c, bool en) {
    if (!c)
        return en ? "Ready" : "Готово";
    if (c == ERROR_ACCESS_DENIED)
        return en ? "Access denied. ETW unavailable. Import is available." : "Нет прав на ETW. Импорт доступен.";
    if (c == ERROR_CANCELLED)
        return en ? "UAC cancelled. No live trace." : "UAC отменён. Живой захват недоступен.";
    if (c == 183 || c == 1450)
        return en ? "ETW conflict or session limit." : "Конфликт или лимит сеансов ETW.";
    if (c == ERROR_BROKEN_PIPE)
        return en ? "Collector disconnected" : "Сборщик отключился";
    if (c == ERROR_BUFFER_OVERFLOW)
        return en ? "Capture limit reached" : "Достигнут лимит записи";
    return string(en ? "Windows error " : "Ошибка Windows ") + to_string(c);
}
struct Nv {
    HMODULE m = nullptr;
    void *gpu = nullptr;
    using Init = int (*)();
    using Device = int (*)(unsigned, void **);
    struct Rates {
        unsigned gpu, memory;
    };
    using Read = int (*)(void *, Rates *);
    Read read = nullptr;
    Init close = nullptr;
    Nv() {
        m = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m)
            return;
        auto init = (Init)GetProcAddress(m, "nvmlInit_v2");
        auto dev = (Device)GetProcAddress(m, "nvmlDeviceGetHandleByIndex_v2");
        auto stop = (Init)GetProcAddress(m, "nvmlShutdown");
        read = (Read)GetProcAddress(m, "nvmlDeviceGetUtilizationRates");
        if (init && dev && stop && read && !init()) {
            close = stop;
            if (dev(0, &gpu))
                gpu = nullptr;
        }
    }
    ~Nv() {
        if (close)
            close();
        if (m)
            FreeLibrary(m);
    }
    int poll() {
        Rates u{};
        return gpu && !read(gpu, &u) ? int(u.gpu) : -1;
    }
};
vector<string> diagnostics(bool en) {
    vector<string> lines;
    MEMORYSTATUSEX mem{sizeof(mem)};
    GlobalMemoryStatusEx(&mem);
    wchar_t model[256] = {};
    DWORD bytes = sizeof(model);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString",
                 RRF_RT_REG_SZ, nullptr, model, &bytes);
    lines.push_back(utf(model) + "   /   " + to_string(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)) + " CPU   /   " +
                    num(mem.ullTotalPhys / 1073741824., 1) + " GB");
    IDXGIFactory1 *fact = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void **)&fact))) {
        for (UINT i = 0; i < 16; i++) {
            IDXGIAdapter1 *a = nullptr;
            if (FAILED(fact->EnumAdapters1(i, &a)))
                break;
            DXGI_ADAPTER_DESC1 d{};
            if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
                lines.push_back(utf(d.Description) + "   /   " + num(d.DedicatedVideoMemory / 1073741824., 1) + " GB");
            a->Release();
        }
        fact->Release();
    }
    DEVMODEW dm{};
    dm.dmSize = sizeof dm;
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm))
        lines.push_back(to_string(dm.dmPelsWidth) + " × " + to_string(dm.dmPelsHeight) + "   /   " +
                        to_string(dm.dmDisplayFrequency) + " Hz    ·    QPC " + num(hz(), 0) + " Hz");
    Handle token;
    TOKEN_ELEVATION el{};
    DWORD l = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.h))
        GetTokenInformation(token, TokenElevation, &el, sizeof el, &l);
    lines.push_back(el.TokenIsElevated ? (en ? "Elevated process" : "Процесс с повышенными правами")
                                       : (en ? "Standard user · ETW rights checked at start"
                                             : "Обычный пользователь · права ETW проверяются при старте"));
    ULONG size = 0;
    bool dxgi = false, kernel = false, dwm = false;
    if (TdhEnumerateProviders(nullptr, &size) == ERROR_INSUFFICIENT_BUFFER && size <= 16 * 1024 * 1024) {
        vector<BYTE> buf(size);
        auto p = (PROVIDER_ENUMERATION_INFO *)buf.data();
        if (!TdhEnumerateProviders(p, &size))
            for (unsigned i = 0; i < p->NumberOfProviders; i++) {
                wstring n = (wchar_t *)(buf.data() + p->TraceProviderInfoArray[i].ProviderNameOffset);
                dxgi |= n == L"Microsoft-Windows-DXGI";
                kernel |= n == L"Microsoft-Windows-DxgKrnl";
                dwm |= n == L"Microsoft-Windows-Dwm-Core";
            }
    }
    auto state = [&](bool b) { return b ? "  ✓" : en ? "  No registration" : "  Нет регистрации"; };
    lines.push_back(string("DXGI") + state(dxgi) + "      DxgKrnl" + state(kernel) + "      DWM" + state(dwm));
    lines.push_back(Nv().poll() >= 0 ? "NVML   ·   1 Hz   /   GPU 0"
                    : en             ? "NVML unavailable in System32"
                                     : "NVML · Нет данных из System32");
    return lines;
}
void Capture::begin(DWORD pid, bool full, bool elevate) {
    worker = thread([=, this] {
        try {
            loop(pid, full, elevate);
        } catch (...) {
            error = ERROR_INVALID_DATA;
        }
        running = false;
        done = true;
    });
}
void Capture::loop(DWORD pid, bool full, bool elevate) {
    Handle target(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    if (!peer(pid, target)) {
        error = ERROR_ACCESS_DENIED;
        return;
    }
    Command cmd{Protocol, pid, full ? 1u : 0u, birth(target)};
    auto id = guid(), user = sid(GetCurrentProcess());
    if (id.empty() || user.empty()) {
        error = ERROR_ACCESS_DENIED;
        return;
    }
    auto acl = L"D:P(A;;GA;;;" + user + L")";
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        error = GetLastError();
        return;
    }
    SECURITY_ATTRIBUTES attr{sizeof(attr), sd, FALSE};
    Handle pipe(CreateNamedPipeW(channel(id).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                 1, 4096, 512 * 1024, 1000, &attr));
    if (!pipe.ok()) {
        error = GetLastError();
        LocalFree(sd);
        return;
    }
    Handle notification(CreateEventW(&attr, FALSE, FALSE, packetEvent(id).c_str()));
    const bool canNotify = notification.ok() && GetLastError() != ERROR_ALREADY_EXISTS;
    LocalFree(sd);
    auto exe = binary().parent_path() / L"FrameLab-Collector.exe";
    auto params = id + L" " + to_wstring(GetCurrentProcessId());
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    SHELLEXECUTEINFOW sh{sizeof(sh)};
    sh.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sh.lpVerb = elevate ? L"runas" : L"open";
    sh.lpFile = exe.c_str();
    sh.lpParameters = params.c_str();
    sh.lpDirectory = sys;
    sh.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sh)) {
        error = GetLastError();
        return;
    }
    Handle helper(sh.hProcess);
    auto t0 = GetTickCount64();
    ULONG connected = 0;
    for (;;) {
        if (!ConnectNamedPipe(pipe, nullptr) && GetLastError() == ERROR_PIPE_CONNECTED)
            break;
        if (stop || GetTickCount64() - t0 > 10000 || WaitForSingleObject(helper, 20) != WAIT_TIMEOUT) {
            error = ERROR_BROKEN_PIPE;
            return;
        }
    }
    if (!GetNamedPipeClientProcessId(pipe, &connected) || connected != GetProcessId(helper)) {
        error = ERROR_ACCESS_DENIED;
        return;
    }
    DWORD n = 0;
    if (!WriteFile(pipe, &cmd, sizeof cmd, &n, nullptr) || n != sizeof cmd) {
        error = ERROR_BROKEN_PIPE;
        return;
    }
    double base = cpuTime(GetCurrentProcess());
    auto last = t0;
    bool sent = false, finished = false;
    unique_ptr<Nv> nv;
    if (full)
        nv = make_unique<Nv>();
    run.frames.reserve(65536);
    CaptureBuffer buffer{run};
    ULONGLONG lastData = GetTickCount64();
    // Each successful read replaces the entire packet. Keep one buffer
    // across empty nonblocking polls as well as successful deliveries.
    Packet p;
    HANDLE wake = nullptr;
    while (!finished) {
        if (stop && !sent) {
            DWORD x = StopCode;
            sent = WriteFile(pipe, &x, sizeof x, &n, nullptr) != FALSE;
        }
        if (!ReadFile(pipe, &p, sizeof p, &n, nullptr)) {
            if (GetLastError() != ERROR_NO_DATA || GetTickCount64() - lastData > 12000) {
                error = ERROR_BROKEN_PIPE;
                break;
            }
            auto why = waitForPacket(helper, wake, stopWake);
            if (why == WAIT_OBJECT_0 + 1)
                ++packetWakes;
            if (why == WAIT_TIMEOUT)
                ++idleTimeouts;
            if (why == WAIT_FAILED) {
                error = GetLastError();
                break;
            }
            if (why == WAIT_OBJECT_0) {
                DWORD pending = 0;
                if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &pending, nullptr) || !pending) {
                    error = ERROR_BROKEN_PIPE;
                    break;
                }
            }
            continue;
        }
        if (n != sizeof p || p.magic != Protocol || p.n > 128 || p.ns > 128) {
            error = ERROR_INVALID_DATA;
            break;
        }
        lastData = GetTickCount64();
        wake = canNotify && p.status == PacketNotify ? notification.h : nullptr;
        if (p.error) {
            if (p.error == ERROR_BUFFER_OVERFLOW)
                buffer.frames({}, max<unsigned>(p.lost, 1));
            lost = buffer.losses();
            error = p.error;
            break;
        }
        if (!p.start) {
            error = ERROR_INVALID_DATA;
            break;
        }
        start = p.start;
        running = true;
        kernel = p.kernel;
        startup = p.startup;
        coverage = p.coverage;
        buffer.frames({p.frames, p.n}, p.lost);
        if (buffer.droppedFrames)
            stop = true;
        if (p.n)
            preview.publish(run.frames);
        for (unsigned i = 0; i < p.ns; i++)
            buffer.signal(p.signals[i]);
        auto m = mark.exchange(0);
        if (m > p.start && buffer.signal({(m - p.start) * 1000. / hz(), 0, Mark}))
            run.coverage |= 1 << Mark;
        if (lastData - last >= 1000 || p.status == 2) {
            last = lastData;
            auto secs = max(.001, (last - t0) / 1000.);
            cpu = max(0., 100 * (cpuTime(GetCurrentProcess()) + p.collectorCpu - base) / secs /
                              GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
            memory = (rss(GetCurrentProcess()) + p.collectorBytes) / 1048576.;
            peakMB = max(peakMB.load(), memory.load());
            if (nv) {
                int val = nv->poll();
                if (val >= 0 && buffer.signal({(ticks() - p.start) * 1000. / hz(), float(val), Load})) {
                    run.coverage |= 1 << Load;
                }
            }
        }
        lost = buffer.losses();
        finished = p.status == 2;
    }
    buffer.finish();
    if (finished && buffer.droppedFrames)
        error = ERROR_BUFFER_OVERFLOW;
    run.coverage |= coverage;
    if ((!error || error == ERROR_BUFFER_OVERFLOW) && !run.frames.empty())
        validate(run);
    if (finished)
        WaitForSingleObject(helper, 3000);
}
} // namespace lab
