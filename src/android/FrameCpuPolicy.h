#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

// Use only the CPUs already allowed for this thread. Discard the lowest
// tier only when the split is clear and the scheduler retains a choice.
struct FrameCpuPolicy {
    template<size_t N>
    static unsigned threshold(const std::array<unsigned,N>& scores) {
        unsigned low = 0;
        for (auto score : scores)
            if (score && (!low || score < low)) low = score;
        if (!low) return 0;
        const unsigned cutoff = low + low/10;
        return std::count_if(scores.begin(),scores.end(),
            [cutoff](unsigned score) { return score > cutoff; }) >= 2 ? cutoff : 0;
    }

    // Ignore isolated late frames. Once busy, keep the cluster stable
    // through the match rather than oscillating as deadlines improve.
    bool busy(std::int64_t remaining, std::int64_t period) {
        if (remaining < period/8) ++tight;
        if (++frames < 30) return false;
        const bool overloaded = tight >= 10;
        frames = tight = 0;
        return overloaded;
    }
private:
    int frames = 0, tight = 0;
};
