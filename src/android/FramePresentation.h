#pragma once

#include <cstdint>

namespace AndroidVideo {
// frameSwapped runs after the current buffer has been submitted. For the
// NEXT buffer allow a refresh for the producer and one for the compositor.
// Pick a real display slot, retaining the cadence across small variations
// in swap duration. Drop the prediction after a stall or refresh change.
class PresentationClock {
public:
    using Time = std::int64_t;
    Time next(Time now, Time deadline, Time period, Time latency) {
        if (period <= 0 || deadline <= 0 || latency < 0 ||
            deadline < now - period || deadline > now + 2 * period)
            return 0;
        const Time center = now + 2 * period + latency;
        const Time predicted = slot_ + period;
        // A fifth of a refresh of hysteresis around the half-period boundary.
        const Time tolerance = period * 7 / 10;
        const Time aim = predicted > center - tolerance && predicted < center + tolerance
                       ? predicted : center;
        const Time first = deadline + latency;
        const Time cycles = (aim - first + period / 2) / period;
        slot_ = first + cycles * period;
        // Request the selected refresh slightly early so rounding at the
        // display boundary cannot defer the buffer to the following one.
        return slot_ - period / 4;
    }
private:
    Time slot_ = 0;
};
} // namespace AndroidVideo
