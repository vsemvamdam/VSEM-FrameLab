#pragma once
#include "lab.hpp"
#include <span>
namespace lab {
// Keep client-side capacity drops separate from upstream packet loss.
// Losing an optional signal must not stop the Present stream.
struct CaptureBuffer {
    Run &run;
    size_t frameLimit = MaxFrames, signalLimit = MaxSignals;
    uint64_t droppedFrames = 0, droppedSignals = 0;
    unsigned upstream = 0;
    double latest = 0;
    vector<double> lossTimes;

    void frames(span<Frame> batch, unsigned lost) {
        for (auto &f : batch) {
            latest = max(latest, f.t);
            if (lost > upstream)
                f.flags |= Gap;
            if (run.frames.size() < frameLimit)
                run.frames.push_back(f);
            else
                ++droppedFrames;
        }
        if (lost > upstream) {
            // The packet can contain several swap chains, or just final counters.
            lossTimes.push_back(latest);
            upstream = lost;
        }
    }
    bool signal(const Signal &s) {
        if (run.signals.size() >= signalLimit) {
            ++droppedSignals;
            return false;
        }
        run.signals.push_back(s);
        return true;
    }
    unsigned losses() const {
        return unsigned(min<uint64_t>(numeric_limits<unsigned>::max(), upstream + droppedFrames + droppedSignals));
    }
    void finish() {
        run.lost = losses();
        if (lossTimes.empty())
            return;
        // Chain delivery order can differ from QPC order. Apply the lookback
        // once, using event times even if the reader drained a delayed batch.
        for (auto &f : run.frames) {
            auto at = lower_bound(lossTimes.begin(), lossTimes.end(), f.t);
            if (at != lossTimes.end() && *at - f.t <= 2500)
                f.flags |= Gap;
        }
    }
};
} // namespace lab
