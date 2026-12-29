#pragma once

#include "config.h"
#include <algorithm>

namespace game {

// Automatic definition: lowers the number of drawn pixels when the graphics card cannot follow, and raises it again
// when there is room. Pure logic (no window), fed with the real duration of every frame.
class AutoScale {
public:
    int  Percent() const { return percent_; }
    void Reset() { *this = AutoScale{}; }

    void Update(float frameSec, float targetFps, bool enabled) {
        if (!enabled) { if (percent_ != 100) Reset(); return; }
        if (frameSec <= 0.0f || frameSec > 0.25f || targetFps < 1.0f) return; // Loading, window moved...
        rest_ = std::max(0.0f, rest_ - frameSec);
        time_ += frameSec;
        ++frames_;
        if (time_ < kGfx.autoLowerSec) return;
        const float mean = time_ / static_cast<float>(frames_), budget = 1.0f / targetFps;
        time_ = 0.0f; frames_ = 0;
        if (rest_ > 0.0f) return; // The definition is not what slows this PC down

        if (mean > budget * 1.10f) {
            calm_ = 0.0f;
            if (justRaised_) raiseWait_ = std::min(120.0f, raiseWait_ * 2.0f); // That was too much: try again much later
            justRaised_ = false;
            if (steps_ == 0) before_ = mean;
            if (steps_ >= 4 && mean > before_ * 0.96f) { // Four steps for nothing: the processor is the limit
                percent_ = 100; steps_ = 0; rest_ = 60.0f;
                return;
            }
            if (percent_ > kGfx.scaleMin) { percent_ = std::max(kGfx.scaleMin, percent_ - kGfx.scaleStep); ++steps_; }
        } else {
            steps_ = 0;
            calm_ += kGfx.autoLowerSec;
            if (calm_ > 2.0f) justRaised_ = false;
            if (calm_ >= raiseWait_ && percent_ < 100) {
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
