#include "deathmatch.h"
#include "city_mesh.h"
#include "raymath.h"
#include <algorithm>
#include <cmath>

// What leaves the car really leaves its launcher. All of this is for the eyes only: the simulated path of the rounds,
// hence the accuracy and the network, does not depend on it.

namespace game {

namespace {

// Places of the launchers in the axes of the car (+x = left), close to the sculpted ones whatever the style
struct LauncherSpots { Vector3 flank; float topY, topZ; Vector3 side; float rearY, rearZ; };
constexpr LauncherSpots kSpots[3] = {
    { { 0.87f, 0.95f, -0.30f }, 1.21f, -1.00f, { 0.57f, 1.34f, -0.27f }, 0.95f, -1.84f },
    { { 1.01f, 1.10f, -0.30f }, 1.43f, -1.23f, { 0.59f, 1.56f, -0.49f }, 1.10f, -1.94f },
    { { 1.26f, 1.52f, -0.45f }, 1.92f, -0.87f, { 0.86f, 2.03f, -0.14f }, 1.73f, -1.45f }
};

float Ease(float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); }

} // namespace

Vector3 DmProjectile::DrawPos(float later) const {
    const float a = age + later;
    Vector3 p = Vector3Add(Vector3Add(pos, Vector3Scale(vel, later)), Vector3Scale(tubeOff, 1.0f - Ease(a / 0.40f)));
    if (kind == DmWeaponKind::HomingMissiles) p.y += 2.6f * std::sin(PI * std::clamp(a / 0.85f, 0.0f, 1.0f));
    return p;
}

Vector3 DmProjectile::DrawDir() const {
    return Vector3Normalize(Vector3Subtract(DrawPos(0.012f), DrawPos()));
}

Vector3 DmMine::DrawPos() const {
    const float t = std::clamp(age / 0.45f, 0.0f, 1.0f);
    if (t >= 1.0f) return pos;
    return { from.x + (pos.x - from.x) * t, from.y + (pos.y - from.y) * t * t + 0.8f * t * (1.0f - t), from.z + (pos.z - from.z) * t };
}

Vector3 DeathmatchWorld::LauncherMouth(const DmCar& car, DmWeaponKind weapon, int round) const {
    const LauncherSpots& s = kSpots[static_cast<int>(car.archetype)];
    const float sd = (round & 1) ? -1.0f : 1.0f;
    Vector3 l{ 0.0f, 1.0f, 0.0f };
    switch (weapon) {
        case DmWeaponKind::Rockets:        l = { sd * s.flank.x, s.flank.y + (round >= 2 ? 0.12f : -0.12f), s.flank.z + 0.70f }; break;
        case DmWeaponKind::HomingMissiles: {
            const float a = -car.launcherYaw, x = sd * 0.21f, z = 0.55f;
            l = { x * std::cos(a) + z * std::sin(a), s.topY + 0.75f, s.topZ - x * std::sin(a) + z * std::cos(a) };
            break;
        }
        case DmWeaponKind::SuperOrbital:   l = { sd * (s.side.x + 0.14f), s.side.y + 0.62f, s.side.z - 0.24f * static_cast<float>((round >> 1) - 1) }; break; // Upright tubes, one behind the other
        case DmWeaponKind::Mines:          l = { 0.0f, s.rearY + 0.15f, s.rearZ - 0.45f }; break;
        case DmWeaponKind::OrbitalStrike:
        case DmWeaponKind::HotPotato:
        case DmWeaponKind::BlackHole:
        case DmWeaponKind::Ghost:
        case DmWeaponKind::Switch:
        case DmWeaponKind::Emp:            l = { 0.0f, s.rearY + 0.70f, s.rearZ }; break;
        default:                           l = { sd * s.flank.x * 0.74f, s.rearY + 0.06f, s.rearZ - 0.25f }; break; // Flares
    }
    return Vector3Transform(l, car.BuildWorldMatrix());
}

void DeathmatchWorld::UpdateLauncher(DmCar& car, CityArena& arena, float dt) {
    if (car.empCharge > 0.0f) {
        car.empCharge -= dt;
        if (car.empCharge <= 0.0f) { car.empCharge = 0.0f; TriggerEmpWave(car, arena); }
    }
    car.launchKick = std::max(0.0f, car.launchKick - 4.5f * dt);
    // The launcher stays out as long as it is still at work
    const bool busy = car.mortarLeft > 0 || car.nitroRamTimer > 0.0f || car.empCharge > 0.0f || car.launchKick > 0.0f || car.secondaryCd > 0.0f;
    DmWeaponKind want = (car.secondaryWeapon != DmWeaponKind::None && car.secondaryAmmo > 0) ? car.secondaryWeapon : DmWeaponKind::None;
    if (want == DmWeaponKind::None && busy) want = car.mountWeapon;
    if (want != car.mountWeapon) {
        car.mountDeploy = std::max(0.0f, car.mountDeploy - 3.6f * dt);
        if (car.mountDeploy <= 0.0f) car.mountWeapon = want;
    } else if (want != DmWeaponKind::None) car.mountDeploy = std::min(1.0f, car.mountDeploy + 2.8f * dt);

    float yaw = 0.0f, rise = 0.0f;
    if (car.mountWeapon == DmWeaponKind::HomingMissiles && car.missileLockId >= 0 && car.missileLockId < static_cast<int>(cars_.size())) {
        const Vector3 t = cars_[static_cast<size_t>(car.missileLockId)].pos;
        const float a = car.yaw - std::atan2(t.x - car.pos.x, t.z - car.pos.z);
        yaw  = std::atan2(std::sin(a), std::cos(a));
        rise = 1.0f;
    }
    if (car.launchKick <= 0.2f) {
        const float d = yaw - car.launcherYaw;
        car.launcherYaw += std::atan2(std::sin(d), std::cos(d)) * std::min(1.0f, 9.0f * dt);
        car.launcherRise += (rise - car.launcherRise) * std::min(1.0f, 7.0f * dt);
    }
}

// Flash, back blast and kick of the car; the round is then drawn from the tube
void DeathmatchWorld::LaunchFx(DmCar& car, DmProjectile& pr, int round) {
    const Vector3 at = LauncherMouth(car, pr.kind, round), d = Vector3Normalize(pr.vel);
    pr.tubeOff = Vector3Subtract(at, pr.pos);
    car.launchKick = 1.0f;
    const bool homing = pr.kind == DmWeaponKind::HomingMissiles, sup = pr.kind == DmWeaponKind::SuperOrbital;
    const Color hot = homing ? Color{ 255, 120, 200, 255 } : (sup ? Color{ 255, 220, 90, 255 } : Color{ 255, 170, 70, 255 });
    const Vector3 back = Vector3Subtract(at, Vector3Scale(d, 1.3f));
    auto rnd = [&](float lo, float hi) { return RngRange(rngState_, lo, hi); };
    AddParticle(ParticleKind::Glow, at, car.vel, hot, 1.5f, 0.14f, 0.8f);
    for (int i = 0; i < (sup ? 3 : 5); ++i) {
        AddParticle(ParticleKind::Fire, back, { car.vel.x * 0.6f - d.x * rnd(4.0f, 13.0f) + rnd(-1.6f, 1.6f), rnd(-0.5f, 2.2f), car.vel.z * 0.6f - d.z * rnd(4.0f, 13.0f) + rnd(-1.6f, 1.6f) },
                    hot, rnd(0.22f, 0.45f), rnd(0.10f, 0.22f), 1.0f);
    }
    for (int i = 0; i < (sup ? 5 : 8); ++i) {
        const unsigned char g = static_cast<unsigned char>(rnd(150.0f, 205.0f));
        AddParticle(ParticleKind::Smoke, back, { car.vel.x * 0.35f - d.x * rnd(1.0f, 9.0f) + rnd(-2.2f, 2.2f), rnd(0.3f, 2.4f), car.vel.z * 0.35f - d.z * rnd(1.0f, 9.0f) + rnd(-2.2f, 2.2f) },
                    Color{ g, g, g, 150 }, rnd(0.35f, 0.70f), rnd(0.7f, 1.5f), 2.2f);
    }
    if (car.id == localPlayerIdx_) AddShakeFrom(car.pos, sup ? 0.20f : 0.26f);
}

// Thick coloured trail that hangs in the street for two to three seconds, one puff every few metres
void DeathmatchWorld::TrailFx(DmProjectile& pr, Vector3 nextPos, float dt) {
    const bool homing = pr.kind == DmWeaponKind::HomingMissiles, sup = pr.kind == DmWeaponKind::SuperOrbital;
    const float gap = (sup ? 3.6f : 2.3f) * (particles_.size() > 650 ? 2.0f : 1.0f);
    const Vector3 a = pr.DrawPos(), dir = pr.DrawDir();
    pr.trail += Vector3Distance(pr.pos, nextPos);
    pr.age   += dt;
    if (pr.trail < gap) return;
    pr.trail = std::fmod(pr.trail, gap);
    if (particles_.size() >= 940) return;
    auto rnd = [&](float lo, float hi) { return RngRange(rngState_, lo, hi); };
    const Vector3 at = Vector3Subtract(a, Vector3Scale(dir, 1.7f + pr.trail));
    const Color smoke = homing ? Color{ 226, 158, 200, 175 } : (sup ? Color{ 214, 196, 140, 140 } : Color{ 222, 176, 134, 175 });
    const Color glow  = homing ? Color{ 255, 70, 180, 190 } : (sup ? Color{ 255, 206, 70, 150 } : Color{ 255, 140, 46, 190 });
    AddParticle(ParticleKind::Smoke, at, { rnd(-0.4f, 0.4f), rnd(0.1f, 0.7f), rnd(-0.4f, 0.4f) }, smoke, 0.42f, rnd(2.0f, 2.9f) * (sup ? 0.7f : 1.0f), 2.8f);
    AddParticle(ParticleKind::Glow,  at, { 0, 0, 0 }, glow, sup ? 0.50f : 0.62f, sup ? 0.40f : 0.65f, 0.5f);
}

// Rocket: orange ball and chunks. Missile: pink flash, a ring high above the street and falling embers. Mortar: golden ball, ring on the ground and earth thrown up
void DeathmatchWorld::ProjectileBlastFx(const DmProjectile& pr, float radius) {
    auto rnd = [&](float lo, float hi) { return RngRange(rngState_, lo, hi); };
    if (pr.kind == DmWeaponKind::HomingMissiles) {
        AddExplosionFx(pr.pos, radius * 0.85f, Color{ 255, 70, 180, 255 }, 6);
        DmShockwave ring{};
        ring.pos = { pr.pos.x, pr.pos.y + 2.4f, pr.pos.z };
        ring.radius = 0.8f; ring.maxRadius = radius * 1.5f; ring.color = Color{ 255, 60, 190, 255 };
        ring.life = ring.maxLife = 0.60f;
        shockwaves_.push_back(ring);
        for (int i = 0; i < 26; ++i) {
            const float a = 2.0f * PI * static_cast<float>(i) / 26.0f, sp = rnd(11.0f, 17.0f);
            AddParticle(ParticleKind::Spark, pr.pos, { std::cos(a) * sp, rnd(10.0f, 20.0f), std::sin(a) * sp }, Color{ 255, 110, 205, 255 }, rnd(0.12f, 0.20f), rnd(0.8f, 1.5f), 0.0f);
        }
        for (int i = 0; i < 6; ++i) AddParticle(ParticleKind::Glow, { pr.pos.x + rnd(-1.5f, 1.5f), pr.pos.y + rnd(0.4f, 2.6f), pr.pos.z + rnd(-1.5f, 1.5f) }, { 0, rnd(1.0f, 4.0f), 0 }, Color{ 255, 80, 190, 210 }, rnd(1.2f, 2.4f), rnd(0.25f, 0.5f), 0.8f);
    } else if (pr.kind == DmWeaponKind::SuperOrbital) {
        AddExplosionFx(pr.pos, radius * 1.25f, Color{ 255, 206, 62, 255 }, 10);
        DmShockwave ring{};
        ring.pos = { pr.pos.x, pr.pos.y + 0.8f, pr.pos.z };
        ring.radius = 1.0f; ring.maxRadius = radius * 1.4f; ring.color = Color{ 255, 190, 60, 255 };
        ring.life = ring.maxLife = 0.55f;
        shockwaves_.push_back(ring);
        for (int i = 0; i < 12; ++i) {
            const float a = rnd(0.0f, 2.0f * PI), sp = rnd(3.0f, 9.0f);
            AddParticle(ParticleKind::Smoke, { pr.pos.x, pr.pos.y + 0.5f, pr.pos.z }, { std::cos(a) * sp, rnd(8.0f, 20.0f), std::sin(a) * sp }, Color{ 118, 104, 84, 190 }, rnd(0.8f, 1.5f), rnd(0.8f, 1.5f), 2.0f);
        }
    } else {
        AddExplosionFx(pr.pos, radius * 1.15f, Color{ 255, 132, 36, 255 }, 18);
        for (int i = 0; i < 9; ++i) { // Burning chunks drawing arcs
            const float a = rnd(0.0f, 2.0f * PI), sp = rnd(8.0f, 18.0f);
            AddParticle(ParticleKind::Fire, { pr.pos.x, pr.pos.y + 0.6f, pr.pos.z }, { std::cos(a) * sp, rnd(6.0f, 15.0f), std::sin(a) * sp }, Color{ 255, 150, 50, 255 }, rnd(0.35f, 0.7f), rnd(0.7f, 1.2f), 0.2f);
        }
    }
}

} // namespace game
