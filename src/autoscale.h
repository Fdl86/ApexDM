#pragma once

#include "config.h"
#include <algorithm>

namespace game {

// Aimed frame rate: lowers the number of drawn pixels when the graphics card cannot follow, and raises it again
// when there is room. Pure logic (no window), fed with the real duration of every frame.
class AutoScale {
public:
    int  Percent() const { return percent_; }
    void Reset() { *this = AutoScale{}; }

    // targetFps: aimed, 0 = off. capFps: rate the pictures cannot exceed (screen with vsync, limit), 0 = none
    void Update(float frameSec, float targetFps, float capFps) {
        if (targetFps < 1.0f) { if (percent_ != 100) Reset(); return; }
        if (frameSec <= 0.0f || frameSec > 0.25f) return; // Loading, window moved...
        const bool capped = capFps >= 1.0f && targetFps >= capFps * 0.98f;
        if (capped) targetFps = capFps;
        rest_ = std::max(0.0f, rest_ - frameSec);
        time_ += frameSec;
        ++frames_;
        if (time_ < kGfx.autoLowerSec) return;
        const float mean = time_ / static_cast<float>(frames_), budget = 1.0f / targetFps;
        time_ = 0.0f; frames_ = 0;
        if (rest_ > 0.0f) return; // The definition is not what slows this PC down

        if (mean > budget * (capped ? 1.10f : 1.04f)) { // At the pace of the screen the measure trembles more
            calm_ = 0.0f;
            if (justRaised_) raiseWait_ = std::min(120.0f, raiseWait_ * 2.0f); // That was too much: try again much later
            justRaised_ = false;
            if (steps_ == 0) before_ = mean;
            if (steps_ >= 4 && mean > before_ * 0.96f) { // Four steps for nothing: the processor is the limit
                percent_ = 100; steps_ = 0; rest_ = 60.0f;
                return;
            }
            const int drop = mean > budget * 1.35f ? 2 : 1; // Far from it: faster
            if (percent_ > kGfx.scaleMin) { percent_ = std::max(kGfx.scaleMin, percent_ - drop * kGfx.scaleStep); steps_ += drop; }
        } else {
            steps_ = 0;
            calm_ += kGfx.autoLowerSec;
            if (calm_ > 2.0f) justRaised_ = false;
            // Not held back by the screen, the spare time is known: no step up that would not fit
            const float next = static_cast<float>(percent_ + kGfx.scaleStep) / static_cast<float>(percent_);
            const bool  fits = capped || mean * next * next <= budget;
            if (calm_ >= raiseWait_ && percent_ < 100 && fits) {
                percent_    = std::min(100, percent_ + kGfx.scaleStep);
                calm_       = 0.0f;
                justRaised_ = true;
            }
        }
    }

private:
    int   percent_ = 100, frames_ = 0, steps_ = 0;
    float time_ = 0.0f, calm_ = 0.0f, rest_ = 0.0f, before_ = 0.0f, raiseWait_ = kGfx.autoRaiseSec;
    bool  justRaised_ = false;
};

} // namespace game
