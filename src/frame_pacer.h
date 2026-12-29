#pragma once

#include <algorithm>
#include <cmath>

namespace game {

// The measured frame time trembles while the pictures reach the screen at a steady pace: evens it out,
// whatever that pace is, without ever drifting away from the real clock
struct FramePacer {
    float avg = 0.0f, owed = 0.0f;
    int   apart = 0; // Frames in a row clearly slower (> 0) or faster (< 0) than the average
    float Smooth(float raw) {
        const bool slow = raw > avg * 1.12f, fast = raw < avg * 0.88f;
        apart = slow ? std::max(1, apart + 1) : fast ? std::min(-1, apart - 1) : 0;
        if (avg <= 0.0f || raw > avg * 2.5f || raw < avg * 0.25f || std::abs(apart) >= 3) { // Real hitch, or the pace has changed
            const float due = std::clamp(owed, -raw * 0.5f, raw * 0.5f);
            avg = raw; owed -= due; apart = 0;
            return std::max(0.0f, raw + due);
        }
        avg  += (raw - avg) * 0.08f;
        owed += raw - avg;
        const float fix = owed * 0.10f;
        owed -= fix;
        return std::max(0.0f, avg + fix);
    }
};

} // namespace game
