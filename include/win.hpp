#pragma once
#include "lab.hpp"
#include "live_preview.hpp"
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <sddl.h>
namespace lab {
inline string utf(const wstring &w) {
    string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr), 0);
    if (!s.empty())
        WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    return s;
}
inline wstring wide(const string &s) {
    wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0), 0);
    if (!w.empty())
        MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
inline fs::path binary() {
    wchar_t buf[32768];
    auto n = GetModuleFileNameW(nullptr, buf, 32768);
    return fs::path(wstring(buf, n));
}
struct Handle {
    HANDLE h = nullptr;
    Handle(HANDLE x = nullptr) : h(x) {}
    ~Handle() {
        if (ok())
            CloseHandle(h);
    }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    bool ok() const { return h && h != INVALID_HANDLE_VALUE; }
    operator HANDLE() const { return h; }
};
inline LONGLONG ticks() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
inline double hz() {
    LARGE_INTEGER q;
    QueryPerformanceFrequency(&q);
    return double(q.QuadPart);
}
inline wstring sid(HANDLE h) {
    Handle tok;
    if (!OpenProcessToken(h, TOKEN_QUERY, &tok.h))
        return {};
    alignas(TOKEN_USER) BYTE mem[512];
    DWORD sz;
    if (!GetTokenInformation(tok, TokenUser, mem, sizeof mem, &sz))
        return {};
    LPWSTR p = nullptr;
    if (!ConvertSidToStringSidW(((TOKEN_USER *)mem)->User.Sid, &p))
        return {};
    wstring s = p;
    LocalFree(p);
    return s;
}
inline bool peer(DWORD id, HANDLE h) {
    DWORD s1, s2;
    auto user = sid(GetCurrentProcess());
    return !user.empty() && id != GetCurrentProcessId() && h && GetProcessId(h) == id &&
           ProcessIdToSessionId(id, &s1) && ProcessIdToSessionId(GetCurrentProcessId(), &s2) && s1 == s2 &&
           user == sid(h);
}
inline wstring guid() {
    GUID g{};
    if (CoCreateGuid(&g) != S_OK)
        return {};
    wchar_t b[40] = {};
    StringFromGUID2(g, b, 40);
    return b;
}
constexpr DWORD Protocol = 0x56460103, StopCode = 0x56460102;
struct Command {
    DWORD magic = Protocol, pid = 0, full = 0;
    ULONGLONG birth = 0;
};
inline ULONGLONG birth(HANDLE h) {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(h, &c, &e, &k, &u))
        return 0;
    return ULONGLONG(c.dwHighDateTime) << 32 | c.dwLowDateTime;
}
inline double cpuTime(HANDLE h) {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(h, &c, &e, &k, &u))
        return 0;
    auto val = [](FILETIME t) { return (double(t.dwHighDateTime) * 4294967296. + t.dwLowDateTime) / 1e7; };
    return val(k) + val(u);
}
inline size_t rss(HANDLE h) {
    PROCESS_MEMORY_COUNTERS m{};
    return GetProcessMemoryInfo(h, &m, sizeof m) ? m.WorkingSetSize : 0;
}
struct Packet {
    DWORD magic = Protocol, status = 0, error = 0, kernel = 0, lost = 0, coverage = 0, n = 0, ns = 0;
    unsigned startup = 0;
    LONGLONG start = 0;
    double collectorCpu = 0;
    uint64_t collectorBytes = 0;
    Frame frames[128]{};
    Signal signals[128]{};
};
static_assert(sizeof(Packet) < 16384);
// Packet layout is unchanged. Status 1 advertises a working auto-reset
// event, 0 keeps compatibility with polling collectors, 2 ends the stream.
constexpr DWORD PacketNotify = 1;
inline wstring packetEvent(const wstring &id) { return L"Local\\VSEM.FrameLab.Packet." + id; }
inline DWORD waitForPacket(HANDLE helper, HANDLE packet, HANDLE stopWake) {
    if (!packet || !stopWake)
        return WaitForSingleObject(helper, 25);
    // The pipe holds the data. Each wake drains it to ERROR_NO_DATA, even
    // if several writes were coalesced. Keep checking the liveness timeout.
    HANDLE handles[]{helper, packet, stopWake};
    return WaitForMultipleObjects(3, handles, FALSE, 500);
}
inline wstring channel(const wstring &id) { return L"\\\\.\\pipe\\VSEM.FrameLab." + id; }
inline wstring benchReady(DWORD pid) { return L"Local\\VSEM.FrameLab.Bench." + to_wstring(pid); }
struct Capture {
    atomic<bool> stop = false, done = false, running = false;
    atomic<unsigned> error = 0, kernel = 0, lost = 0, coverage = 0, startup = 0;
    atomic<LONGLONG> start = 0, mark = 0;
    atomic<double> cpu = 0, memory = 0, peakMB = 0;
    // Only the worker updates these. Bench diagnostics read them after done.
    unsigned packetWakes = 0, idleTimeouts = 0;
    Run run;
    LivePreview preview;
    Handle stopWake{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    thread worker;
    void begin(DWORD pid, bool full, bool elevate);
    void loop(DWORD pid, bool full, bool elevate);
    void requestStop() {
        stop = true;
        if (stopWake.ok())
            SetEvent(stopWake);
    }
    ~Capture() {
        requestStop();
        if (worker.joinable())
            worker.join();
    }
};
vector<pair<DWORD, wstring>> targets(bool cs);
vector<string> diagnostics(bool en);
string errorText(unsigned code, bool en);
} // namespace lab
