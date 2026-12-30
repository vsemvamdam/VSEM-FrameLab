#pragma once
#include "win.hpp"
#include <evntrace.h>
#include <evntcons.h>
#include <tdh.h>
#include <set>
namespace lab {
struct Sys {
    struct Raw {
        Signal s;
        DWORD tid;
    };
    array<Raw, 8192> ring{};
    atomic<unsigned> head = 0, tail = 0, lost = 0, coverage = 0, error = 0;
    atomic<bool> closing = false;
    map<DWORD, LONGLONG> ready;
    map<DWORD, int> lastL3;
    map<int, int> cache;
    map<uint64_t, pair<uint64_t, unsigned>> images;
    map<pair<DWORD, USHORT>, int> providers;
    map<array<DWORD, 4>, map<wstring, pair<unsigned, unsigned>, less<>>> fields;
    set<DWORD> watched;
    mutex gate;
    thread consumer;
    TRACEHANDLE session = 0, trace = INVALID_PROCESSTRACE_HANDLE;
    LONGLONG origin = 0;
    double scale = 0;
    DWORD pid = 0;
    void start(DWORD, LONGLONG);
    void stop();
    void track(DWORD tid) {
        lock_guard l(gate);
        if (watched.size() < 4096)
            watched.insert(tid);
    }
    bool pop(Raw &v) {
        auto t = tail.load();
        if (t == head)
            return false;
        v = ring[t % ring.size()];
        tail = t + 1;
        return true;
    }
    void event(EVENT_RECORD *);
    void optional();
    ~Sys() { stop(); }
};
inline ULONG losses(TRACEHANDLE h, ULONG control = EVENT_TRACE_CONTROL_QUERY) {
    struct P {
        EVENT_TRACE_PROPERTIES p;
        wchar_t data[1024];
    } p{};
    p.p.Wnode.BufferSize = sizeof p;
    p.p.LoggerNameOffset = sizeof(p.p);
    if (h && ControlTraceW(h, nullptr, &p.p, control) == ERROR_SUCCESS)
        return p.p.EventsLost + p.p.RealTimeBuffersLost + p.p.LogBuffersLost;
    return 0;
}
} // namespace lab
