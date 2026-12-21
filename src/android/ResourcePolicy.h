#pragma once
#include <algorithm>

// Preferences are permanent. A low-memory notification can only lower the
// live rewind budget, never overwrite a user's preferred capacity.
struct AndroidResourcePolicy {
    static constexpr int defaultRewindMiB(bool small) { return small ? 32 : 64; }
    static constexpr int imageSlots(bool small) { return small ? 12 : 24; }
    bool pressure=false;
    int rewindMiB(int requested) const {
        return pressure ? std::min(requested,16) : requested;
    }
    // A transition through inactive, hidden and suspended is one absence.
    bool away=false, hidden=false;
    bool leave(bool invisible) {
        hidden |= invisible;
        const bool first=!away;
        away=true;
        return first;
    }
    bool resume() {
        const bool wasHidden=hidden;
        hidden=away=false;
        return wasHidden;
    }
};
