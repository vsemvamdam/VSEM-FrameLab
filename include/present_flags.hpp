#pragma once
#include "lab.hpp"
#include "PresentData/PresentMonTraceConsumer.hpp"

namespace lab {
// Match PresentMon v1's Dropped column. Unknown is not evidence of a
// successful display, but still contributes to the Present timeline.
inline unsigned presentFlags(PresentResult state, bool hasDisplayData) {
    unsigned flags = state == PresentResult::Presented ? 0u : unsigned(Dropped);
    if (state == PresentResult::Unknown || !hasDisplayData)
        flags |= Unknown;
    return flags;
}
} // namespace lab
