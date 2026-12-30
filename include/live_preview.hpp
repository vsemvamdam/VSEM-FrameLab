#pragma once
#include "lab.hpp"
#include <atomic>
#include <mutex>

namespace lab {
// Only the capture thread reads the growing session. The UI owns a copy of
// the visible tail, so hiding it never removes frames from the recording.
class LivePreview {
    static constexpr size_t Limit = 16384;
    static constexpr double WindowMs = 7000;
    atomic<bool> enabled{false};
    mutex gate;
    deque<Frame> tail;
    size_t consumed = 0;

  public:
    void show(bool visible) {
        if (enabled.exchange(visible) && !visible) {
            lock_guard lock(gate);
            tail.clear();
            consumed = 0;
        }
    }
    void publish(const vector<Frame> &frames) {
        if (!enabled.load() || frames.empty())
            return;
        lock_guard lock(gate);
        if (!enabled.load())
            return;
        // Rebuild from the last few seconds after restore, even if recording
        // started while minimized. Never scan an entire long capture.
        auto first = frames.size();
        auto cutoff = frames.back().t - WindowMs;
        while (first > consumed && frames.size() - first < Limit && frames[first - 1].t >= cutoff)
            --first;
        if (first > consumed)
            tail.clear();
        tail.insert(tail.end(), frames.begin() + first, frames.end());
        consumed = frames.size();
        while (tail.size() > Limit || (!tail.empty() && tail.front().t < cutoff))
            tail.pop_front();
    }
    vector<Frame> snapshot() {
        lock_guard lock(gate);
        return {tail.begin(), tail.end()};
    }
};
} // namespace lab
