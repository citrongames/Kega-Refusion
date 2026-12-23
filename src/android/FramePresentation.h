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
        if (!valid(now, deadline, period, latency))
            return 0;
        return select(deadline + latency, period, now + 2 * period + latency, period * 7 / 10);
    }

    // With direct output we know when THIS buffer is about to be submitted.
    // Use completed GPU fences from earlier frames without waiting on the GPU.
    void completed(Time duration) {
        if (duration <= 0 || !period_ || duration > 2 * period_) return;
        cost_ += (duration - cost_) / 8;
    }
    Time current(Time now, Time deadline, Time period, Time latency) {
        if (!valid(now, deadline, period, latency)) return 0;
        // The reported interval drifts slightly even at a fixed refresh rate.
        if (period > period_ + period_ / 20 || period < period_ - period_ / 20 ||
            now - last_ > 3 * period) {
            period_ = period;
            cost_ = period / 4;
            slot_ = 0;
        }
        last_ = now;
        // Aiming 3/4 of a refresh past GPU completion allows the next
        // buffer to keep its slot despite variations in CPU and GPU load.
        const Time center = now + cost_ + period * 3 / 4 + latency;
        const Time previous = slot_;
        const Time target = select(deadline + latency, period, center, period * 3 / 4);
        // Do not add a refresh of latency after a transient GPU spike if
        // the earlier slot still has enough headroom. Never reuse a slot
        // already requested by the preceding frame to shorten the queue.
        const Time earlier = slot_ - period;
        if (earlier > previous + period / 2 && earlier >= deadline + latency &&
            earlier - latency >= now + cost_ + period / 8 &&
            earlier - latency > now + period / 2) {
            slot_ = earlier;
            return target - period;
        }
        return target;
    }
private:
    Time select(Time first, Time period, Time center, Time tolerance) {
        const Time predicted = slot_ + period;
        const Time aim = predicted > center - tolerance && predicted < center + tolerance
                       ? predicted : center;
        const Time cycles = aim > first ? (aim - first + period / 2) / period : 0;
        slot_ = first + cycles * period;
        // Allow for rounding at the display boundary.
        return slot_ - period / 4;
    }
    static bool valid(Time now, Time deadline, Time period, Time latency) {
        return period > 0 && deadline > 0 && latency >= 0 &&
               deadline >= now - period && deadline <= now + 2 * period;
    }
    Time cost_ = 0;
    Time period_ = 0;
    Time last_ = 0;
    Time slot_ = 0;
};
} // namespace AndroidVideo
