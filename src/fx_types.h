#pragma once

#include "config.h"
#include "raylib.h"
#include "vehicles.h"
#include <cstdint>

namespace game {

enum class ParticleKind : uint8_t {
    Smoke = 0, // Lit billowing puff, alpha blended
    Spark,     // Streak stretched along its speed
    Fire,      // Burning gas, additive
    Glow,      // Plain soft light
    Casing     // Brass case bouncing on the ground
};

struct Particle {
    Vector3      pos;
    Vector3      vel;
    Color        color;
    float        size;
    float        life;
    float        maxLife;
    float        groundY = -1.0e6f;
    ParticleKind kind = ParticleKind::Smoke;
    float        grow = 1.2f;      // Size gained over its life (1 = doubles)
};

// Burnt patch left on the ground by an explosion
struct ScorchMark {
    Vector3 pos{ 0, 0, 0 };
    float   radius = 3.0f;
    float   life   = 22.0f;
    float   seed   = 0.0f;
};

// Bumper, wing or mirror torn off a car, tumbling on the ground
struct DetachedCarPart {
    Vector3          pos{ 0, 0, 0 };
    Vector3          vel{ 0, 0, 0 };
    float            yaw     = 0.0f;
    float            pitch   = 0.0f;
    float            roll    = 0.0f;
    Vector3          angVel{ 0, 0, 0 };
    float            life    = 0.0f;
    float            maxLife = 5.5f;
    float            groundY = 0.0f;
    int              bounces = 0;
    DmArchetype      archetype   = DmArchetype::ArmoredMuscle;
    DetachedPartKind kind        = DetachedPartKind::Front;
    int              look        = 0;
};

} // namespace game