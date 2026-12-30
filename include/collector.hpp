#pragma once
#include "win.hpp"
#include <iterator>
namespace lab {
// Alias only the threads observed in this capture. An exhausted table can
// still resolve known threads, without allocating a node on every Present.
class ThreadAliases {
    map<DWORD, unsigned> ids;
    const unsigned limit;

  public:
    explicit ThreadAliases(unsigned maxEntries = 65535) : limit(maxEntries) {}
    unsigned operator()(DWORD tid) {
        if (!tid)
            return 0;
        if (ids.size() >= limit) {
            auto it = ids.find(tid);
            return it == ids.end() ? 0u : it->second;
        }
        return ids.try_emplace(tid, unsigned(ids.size() + 1)).first->second;
    }
};

using FocusHistory = deque<pair<uint64_t, bool>>;
inline bool focusedThroughout(const FocusHistory &focus, uint64_t start, uint64_t end) {
    auto entry = upper_bound(focus.begin(), focus.end(), end, [](uint64_t t, const auto &e) { return t < e.first; });
    if (entry == focus.begin())
        return false;
    --entry;
    return entry->second && entry->first <= start;
}
struct Flow {
    uint64_t present = 0, screen = 0;
    unsigned alias = 0;
    bool gap = false;
    void markGap() {
        gap = true;
        screen = 0;
    }
    void display(Frame &frame, uint64_t at, double scale, const FocusHistory &focus) {
        // Discarded Presents can span a focus change between display updates.
        if (screen && at > screen)
            frame.shown = focusedThroughout(focus, screen, at) ? float((at - screen) * scale) : -1.f;
        screen = at;
    }
};
struct PipeWriter {
    HANDLE pipe, parent;
    bool ok = true;
    ULONGLONG lastSample = 0;
    HANDLE notification = nullptr;
    bool send(Packet &p) {
        if (!ok)
            return false;
        DWORD written = 0;
        auto when = GetTickCount64();
        if (!lastSample || when - lastSample >= 750 || p.status == 2) {
            lastSample = when;
            p.collectorCpu = cpuTime(GetCurrentProcess());
            p.collectorBytes = rss(GetCurrentProcess());
        }
        for (int n = 0; n < 50; n++) {
            if (WriteFile(pipe, &p, sizeof p, &written, nullptr) && written == sizeof p) {
                p.n = p.ns = 0;
                if (notification)
                    SetEvent(notification);
                return true;
            }
            if (WaitForSingleObject(parent, 10) != WAIT_TIMEOUT)
                break;
        }
        return ok = false;
    }
    bool append(Packet &p, const Frame &f) {
        if (!ok || p.n >= size(p.frames))
            return ok = false;
        p.frames[p.n++] = f;
        return p.n < size(p.frames) || send(p);
    }
    bool append(Packet &p, const Signal &s) {
        if (!ok || p.ns >= size(p.signals))
            return ok = false;
        p.signals[p.ns++] = s;
        return p.ns < size(p.signals) || send(p);
    }
};
} // namespace lab
