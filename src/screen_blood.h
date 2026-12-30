#pragma once

#include "raylib.h"
#include <vector>

namespace game {

class DeathmatchWorld;

// A few drops on the lens when the player's own car hits a pedestrian: they land, run down and vanish within seconds
class ScreenBlood {
public:
    void Init();      // Needs the graphics card (or a worker, see bg::)
    void Shutdown();
    void Update(float dt, const DeathmatchWorld& dm, bool enabled);
    void Draw(float strength) const;
    void Splash(float power);
    void Clear() { drops_.clear(); }
    bool Empty() const { return drops_.empty(); }

private:
    struct Drop {
        float x, y;             // Of the screen height, from its centre
        float r;                // Radius, of the screen height
        float vy = 0.0f, trail = 0.0f, push = 0.0f;
        float age = 0.0f, life = 2.5f, delay = 0.0f, wobble = 0.0f, seed = 0.0f;
    };
    std::vector<Drop> drops_;
    Shader            shader_{};
    int               locDrop_ = -1;
    int               seenHits_ = 0;
    float             wait_ = 0.0f;
};

} // namespace game
