#pragma once

#include "FramePacer.h"
#include <algorithm>

// Align input sampling with scanout without changing the emulated frame rate.
// The fractional audio deadline remains the reference, so e.g. 60 fps at
// 144 Hz can use alternating gaps of two and three refreshes.
class DisplayPacer {
public:
    qint64 schedule(FramePacer& clock, qint64 ready, qint64 deadline, qint64 frame,
                    qint64 blank, qint64 refresh, qint64 audioUs, bool windowed = false) {
        if (refresh <= 0 || frame <= 0 || refresh > frame + frame / 100 ||
            !blank || blank > ready + refresh || ready - blank > 3 * frame) {
            reset();
            return deadline;
        }
        // When the compositor can pick between multiple refreshes, keep
        // the regular audio clock and avoid adding jitter to input polling.
        if (windowed && 2 * refresh <= frame) {
            reset();
            return deadline;
        }
        const bool start = windowed != windowed_ || previousRefresh_ != refresh || ready - last_ > 3 * frame;
        previousRefresh_ = refresh;
        windowed_ = windowed;
        if (start) {
            unsuitable_ = false;
            last_ = 0;
        }
        if (unsuitable_) { last_ = ready; return deadline; }
        if (deadline <= ready || deadline > ready + 2 * frame) return deadline;

        // Leave time for the core, rendering and the driver. On fast displays
        // there can be more than one usable refresh per game frame.
        // A composed swap does not wait in the driver's flip queue.
        const auto lead = windowed ? refresh / 3 : std::min(frame * 2 / 3, refresh * 4 / 3);
        const auto origin = blank - lead;
        auto wake = origin + qRound64(double(deadline - origin) / refresh) * refresh;
        if (start && !windowed && frame <= refresh + refresh / 100) {
            // Let old buffers drain once on acquisition, within audio headroom.
            const auto slack = std::min(2 * refresh, audioUs * 1000 - refresh / 2);
            while (wake + refresh <= deadline + slack && wake + refresh < ready + frame * 3)
                wake += refresh;
            if (wake > deadline) clock.reset(wake);
        } else if (last_ && wake < last_ + refresh / 2) {
            // The previous sample already used this refresh. If audio actually
            // needs a higher rate than the screen can show, release the lock.
            if (audioUs * 1000 < refresh / 2) unsuitable_ = true;
            wake = last_ + refresh;
            clock.reset(wake);
        }
        if (wake < ready + frame / 16) wake = deadline;
        last_ = wake;
        return wake;
    }

    void reset() { last_ = previousRefresh_ = 0; unsuitable_ = false; }

private:
    bool unsuitable_ = false;
    bool windowed_ = false;
    qint64 last_ = 0;
    qint64 previousRefresh_ = 0;
};
