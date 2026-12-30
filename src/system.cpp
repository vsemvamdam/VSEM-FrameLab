#include "system.hpp"
#include <cwctype>
namespace lab {
namespace {
constexpr GUID ThreadGuid = {0x3d6fa8d1, 0xfe05, 0x11d0, {0x9d, 0xda, 0, 0xc0, 0x4f, 0xd7, 0xba, 0x7c}};
constexpr GUID DiskGuid = {0x3d6fa8d4, 0xfe05, 0x11d0, {0x9d, 0xda, 0, 0xc0, 0x4f, 0xd7, 0xba, 0x7c}};
constexpr GUID PageGuid = {0x3d6fa8d3, 0xfe05, 0x11d0, {0x9d, 0xda, 0, 0xc0, 0x4f, 0xd7, 0xba, 0x7c}};
constexpr GUID PerfGuid = {0xce1dbfb4, 0x137e, 0x4da6, {0x87, 0xb0, 0x3f, 0x59, 0xaa, 0x10, 0x2c, 0xbc}};
constexpr GUID ImgGuid = {0x2cb15d1d, 0x5fc1, 0x11d2, {0xab, 0xe1, 0, 0xa0, 0xc9, 0x11, 0xf5, 0x18}};
void WINAPI receive(EVENT_RECORD *r) noexcept {
    auto s = static_cast<Sys *>(r->UserContext);
    try {
        s->event(r);
    } catch (...) {
        ++s->lost;
    }
}
wstring nameAt(const vector<BYTE> &buf, DWORD off) {
    if (!off || off >= buf.size() || off % 2)
        return {};
    auto p = (wchar_t *)(buf.data() + off);
    size_t cap = (buf.size() - off) / 2;
    size_t n = wcsnlen(p, cap);
    if (n >= cap)
        return {};
    return wstring(p, n);
}
} // namespace
// Enable only manifest events whose registered task name describes the condition.
// No audio sample, file name, or general user event payload is forwarded.
void Sys::optional() {
    auto lib = GetModuleHandleW(L"tdh.dll");
    if (!lib)
        return;
    using Enum = ULONG(WINAPI *)(const GUID *, void *, ULONG *);
    using Info = ULONG(WINAPI *)(const GUID *, const EVENT_DESCRIPTOR *, PTRACE_EVENT_INFO, ULONG *);
    auto list = (Enum)GetProcAddress(lib, "TdhEnumerateManifestProviderEvents");
    auto info = (Info)GetProcAddress(lib, "TdhGetManifestEventInformation");
    ULONG size = 0;
    if (!info || !list || TdhEnumerateProviders(nullptr, &size) != ERROR_INSUFFICIENT_BUFFER || size > 16777216)
        return;
    vector<BYTE> buffer(size);
    auto pro = (PROVIDER_ENUMERATION_INFO *)buffer.data();
    if (TdhEnumerateProviders(pro, &size))
        return;
    for (unsigned i = 0; i < pro->NumberOfProviders; i++) {
        auto &pr = pro->TraceProviderInfoArray[i];
        auto id = pr.ProviderGuid;
        auto n = nameAt(buffer, pr.ProviderNameOffset);
        int k = n == L"Microsoft-Windows-DxgKrnl"                  ? Evict
                : n == L"Microsoft-Windows-Dwm-Core"               ? Dwm
                : n == L"Microsoft-Windows-Audio-Glitch-Detection" ? Audio
                                                                   : -1;
        if (k < 0)
            continue;
        ULONG sz = 0;
        if (list(&id, nullptr, &sz) != ERROR_INSUFFICIENT_BUFFER || sz > 2097152 || sz < 8)
            continue;
        vector<BYTE> data(sz);
        if (list(&id, data.data(), &sz))
            continue;
        auto total = *(ULONG *)data.data();
        if (total > (sz - 8) / sizeof(EVENT_DESCRIPTOR))
            continue;
        auto events = (EVENT_DESCRIPTOR *)(data.data() + 8);
        struct Filter {
            BOOLEAN in = TRUE;
            BYTE unused = 0;
            USHORT count = 0;
            USHORT ids[64] = {};
        } filter;
        for (unsigned j = 0; j < total && filter.count < 64; j++) {
            ULONG len = 0;
            if (info(&id, events + j, nullptr, &len) != ERROR_INSUFFICIENT_BUFFER || len > 1048576 ||
                len < sizeof(TRACE_EVENT_INFO))
                continue;
            vector<BYTE> record(len);
            auto tei = (TRACE_EVENT_INFO *)record.data();
            if (info(&id, events + j, tei, &len))
                continue;
            auto task = nameAt(record, tei->TaskNameOffset);
            transform(task.begin(), task.end(), task.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
            if (task.find(k == Evict ? L"evict" : L"glitch") == wstring::npos &&
                !(k == Dwm && task.find(L"missed") != wstring::npos))
                continue;
            if (find(filter.ids, filter.ids + filter.count, events[j].Id) == filter.ids + filter.count)
                filter.ids[filter.count++] = events[j].Id;
        }
        if (!filter.count)
            continue;
        EVENT_FILTER_DESCRIPTOR desc{(ULONGLONG)&filter, ULONG(4 + filter.count * 2), 0x80000200};
        ENABLE_TRACE_PARAMETERS par{};
        par.Version = 2;
        par.EnableFilterDesc = &desc;
        par.FilterDescCount = 1;
        if (!EnableTraceEx2(session, &id, EVENT_CONTROL_CODE_ENABLE_PROVIDER, 5, 0, 0, 0, &par)) {
            for (int j = 0; j < filter.count; j++)
                providers[{id.Data1, filter.ids[j]}] = k;
            coverage |= 1u << k;
        }
    }
}
void Sys::start(DWORD target, LONGLONG t) {
    pid = target;
    origin = t;
    scale = 1000. / hz();
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
    if (len && len < 16777216) {
        vector<BYTE> b(len);
        int group = 0;
        if (GetLogicalProcessorInformationEx(RelationCache, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)b.data(), &len))
            for (DWORD at = 0; at < len;) {
                auto p = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(b.data() + at);
                if (!p->Size || p->Size > len - at)
                    break;
                if (p->Cache.Level == 3) {
                    auto g = p->Cache.GroupMask;
                    int base = 0;
                    for (WORD j = 0; j < g.Group; j++)
                        base += GetActiveProcessorCount(j);
                    for (int i = 0; i < 64; i++)
                        if (g.Mask & (KAFFINITY(1) << i))
                            cache[i + base] = group;
                    group++;
                }
                at += p->Size;
            }
    }
    struct Props {
        EVENT_TRACE_PROPERTIES p;
        wchar_t name[256];
    } b{};
    auto &p = b.p;
    p.Wnode.BufferSize = sizeof b;
    p.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    p.Wnode.ClientContext = 1;
    if (FAILED(CoCreateGuid(&p.Wnode.Guid))) {
        error = ERROR_INVALID_DATA;
        return;
    }
    p.LoggerNameOffset = sizeof p;
    p.LogFileMode = EVENT_TRACE_REAL_TIME_MODE | EVENT_TRACE_SYSTEM_LOGGER_MODE;
    p.FlushTimer = 1;
    p.EnableFlags = EVENT_TRACE_FLAG_CSWITCH | EVENT_TRACE_FLAG_DISPATCHER | EVENT_TRACE_FLAG_DPC |
                    EVENT_TRACE_FLAG_INTERRUPT | EVENT_TRACE_FLAG_DISK_IO | EVENT_TRACE_FLAG_DISK_IO_INIT |
                    EVENT_TRACE_FLAG_MEMORY_HARD_FAULTS | EVENT_TRACE_FLAG_IMAGE_LOAD | EVENT_TRACE_FLAG_THREAD |
                    EVENT_TRACE_FLAG_PROCESS;
    auto name = L"VSEM.System." + guid();
    error = StartTraceW(&session, name.c_str(), &p);
    if (error) {
        session = 0;
        return;
    }
    optional();
    EVENT_TRACE_LOGFILEW log{};
    log.LoggerName = name.data();
    log.EventRecordCallback = receive;
    log.Context = this;
    log.ProcessTraceMode =
        PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD | PROCESS_TRACE_MODE_RAW_TIMESTAMP;
    trace = OpenTraceW(&log);
    if (trace == INVALID_PROCESSTRACE_HANDLE) {
        error = GetLastError();
        stop();
        return;
    }
    consumer = thread([this, h = trace]() mutable {
        auto rc = ProcessTrace(&h, 1, nullptr, nullptr);
        if (!closing)
            error = rc ? rc : ERROR_BROKEN_PIPE;
    });
}
void Sys::stop() {
    closing = true;
    if (session) {
        auto before = losses(session);
        lost += max(before, losses(session, EVENT_TRACE_CONTROL_STOP));
        session = 0;
    }
    if (trace != INVALID_PROCESSTRACE_HANDLE) {
        CloseTrace(trace);
        trace = INVALID_PROCESSTRACE_HANDLE;
    }
    if (consumer.joinable())
        consumer.join();
}
void Sys::event(EVENT_RECORD *r) {
    auto &h = r->EventHeader;
    auto id = h.ProviderId;
    auto op = h.EventDescriptor.Opcode;
    auto now = h.TimeStamp.QuadPart;
    if (now < origin)
        return;
    auto push = [&](int k, double v, DWORD tid = 0, unsigned driver = 0) {
        if (v < 0 || v > 60000)
            return;
        auto pos = head.load();
        if (pos - tail >= ring.size()) {
            ++lost;
            return;
        }
        ring[pos % ring.size()] = {{(now - origin) * scale, float(v), k, 0, driver}, tid};
        head = pos + 1;
        coverage |= 1u << k;
    };
    if (auto it = providers.find({id.Data1, h.EventDescriptor.Id}); it != providers.end()) {
        if (it->second != Evict || h.ProcessId == pid)
            push(it->second, 0);
        return;
    }
    bool th = id == ThreadGuid && (op == 36 || op == 50), disk = id == DiskGuid && (op == 10 || op == 11),
         pf = id == PageGuid && op == 32, perf = id == PerfGuid && (op == 66 || op == 67 || op == 68 || op == 69),
         img = id == ImgGuid;
    if (!(th || disk || pf || perf || img) || !r->UserDataLength)
        return;
    // Cache fixed-width offsets only for this exact TDH schema. Stop at variable fields.
    auto key = array<DWORD, 4>{id.Data1, DWORD(op), DWORD(h.EventDescriptor.Version),
                               DWORD(h.Flags & EVENT_HEADER_FLAG_64_BIT_HEADER)};
    if (!fields.count(key)) {
        if (fields.size() > 256)
            return;
        auto &m = fields[key];
        ULONG len = 0;
        if (TdhGetEventInformation(r, 0, nullptr, nullptr, &len) != ERROR_INSUFFICIENT_BUFFER || len > 1048576 ||
            len < sizeof(TRACE_EVENT_INFO))
            return;
        vector<BYTE> b(len);
        auto ti = (TRACE_EVENT_INFO *)b.data();
        if (TdhGetEventInformation(r, 0, nullptr, ti, &len))
            return;
        if (ti->TopLevelPropertyCount >
            (len - offsetof(TRACE_EVENT_INFO, EventPropertyInfoArray)) / sizeof(EVENT_PROPERTY_INFO))
            return;
        unsigned off = 0;
        for (unsigned j = 0; j < ti->TopLevelPropertyCount; j++) {
            auto &p = ti->EventPropertyInfoArray[j];
            if (p.Flags & (PropertyStruct | PropertyParamCount | PropertyParamLength) || p.count > 1)
                break;
            auto typ = p.nonStructType.InType;
            unsigned n = typ == 16 || typ == 308 ? (key[3] ? 8 : 4) : p.length;
            if (!n || n > 64 || off + n > r->UserDataLength)
                break;
            m[nameAt(b, p.NameOffset)] = {off, n};
            off += n;
        }
    }
    auto &layout = fields[key];
    auto get = [&](const wchar_t *field) -> uint64_t {
        auto f = layout.find(field);
        if (f == layout.end())
            return 0;
        auto [off, n] = f->second;
        if ((n != 4 && n != 8) || off + n > r->UserDataLength)
            return 0;
        uint64_t val = 0;
        memcpy(&val, (BYTE *)r->UserData + off, n);
        return val;
    };
    auto tracked = [&](DWORD tid) {
        if (!tid)
            return false;
        unique_lock guard(gate, try_to_lock);
        return guard && watched.count(tid) > 0;
    };
    if (th) {
        DWORD tid = DWORD(get(op == 50 ? L"TThreadId" : L"NewThreadId"));
        if (!tracked(tid))
            return;
        if (op == 50) {
            ready[tid] = now;
            return;
        }
        if (auto it = ready.find(tid); it != ready.end()) {
            double ms = (now - it->second) * scale;
            if (ms >= .25)
                push(Ready, ms, tid);
            ready.erase(it);
            coverage |= 1u << Ready;
        }
        int cpu = h.Flags & EVENT_HEADER_FLAG_PROCESSOR_INDEX ? r->BufferContext.ProcessorIndex
                                                              : r->BufferContext.ProcessorNumber;
        if (cache.count(cpu)) {
            if (lastL3.count(tid) && lastL3[tid] != cache[cpu])
                push(L3, 0, tid);
            lastL3[tid] = cache[cpu];
            coverage |= 1u << L3;
        }
    } else if (img) {
        auto base = get(L"ImageBase"), size = get(L"ImageSize");
        if (base >> 63) {
            if (op == 2)
                images.erase(base);
            else if (size && images.size() < 4096) {
                // Only known module names can cross the collector boundary as enum values.
                unsigned number = unsigned(images.size() + 100);
                PROPERTY_DATA_DESCRIPTOR prop{};
                prop.PropertyName = (ULONGLONG)L"FileName";
                prop.ArrayIndex = ULONG_MAX;
                wchar_t name[512]{};
                ULONG bytes = 0;
                if (TdhGetPropertySize(r, 0, nullptr, 1, &prop, &bytes) == 0 && bytes > 0 && bytes < sizeof(name) &&
                    bytes % 2 == 0 && TdhGetProperty(r, 0, nullptr, 1, &prop, bytes, (PBYTE)name) == 0) {
                    auto path = wcsrchr(name, L'\\');
                    auto file = utf(path ? path + 1 : name);
                    for (unsigned i = 0; i < DriverNames.size(); i++)
                        if (!_stricmp(file.c_str(), DriverNames[i]))
                            number = i + 1;
                }
                images[base] = {size, number};
            }
        }
    } else if (perf) {
        auto start = get(L"InitialTime"), address = get(L"Routine");
        if (!start || start > uint64_t(now))
            return;
        double ms = (now - start) * scale;
        int kind = op == 67 ? Isr : Dpc;
        coverage |= 1u << kind;
        if (ms < .2)
            return;
        unsigned module = 0;
        auto it = images.upper_bound(address);
        if (it != images.begin()) {
            --it;
            if (address - it->first < it->second.first)
                module = it->second.second;
        }
        push(kind, ms, 0, module);
    } else if (pf || disk) {
        DWORD tid = DWORD(get(pf ? L"ThreadId" : L"IssuingThreadId"));
        if (!tracked(tid) && h.ProcessId != pid)
            return;
        auto delta = get(L"HighResResponseTime");
        if (pf)
            push(Fault, 0, tid);
        else if (delta)
            push(Disk, delta * scale, tid);
    }
}
} // namespace lab
