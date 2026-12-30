// Facades: marks left by the shots, pieces falling into the street, corners torn off before the collapse
#include "deathmatch.h"
#include "city_mesh.h"
#include "city_plan.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

namespace game {

// ============================================================================
// Marks (kept in the axes of the building, drawn by the facade shader)
// ============================================================================

// Closest wall of the building: position along the wall, height, side 0..3 (+X, -X, +Z, -Z)
static Vector3 WallPoint(const CityBuilding& b, Vector3 at) {
    const Vector2 l = b.ToLocal(at.x, at.z);
    const float y = std::clamp(at.y - b.center.y, 0.3f, b.height);
    if (b.halfW - std::fabs(l.x) < b.halfD - std::fabs(l.y)) return { std::clamp(l.y, -b.halfD, b.halfD), y, l.x > 0.0f ? 0.0f : 1.0f };
    return { std::clamp(l.x, -b.halfW, b.halfW), y, l.y > 0.0f ? 2.0f : 3.0f };
}

static Vector3 WallNormal(const CityBuilding& b, float side) {
    const Vector2 d = side < 0.5f ? b.DirToWorld(1, 0) : (side < 1.5f ? b.DirToWorld(-1, 0) : (side < 2.5f ? b.DirToWorld(0, 1) : b.DirToWorld(0, -1)));
    return { d.x, 0.0f, d.y };
}

// A new hole, or a wider one when the shots land at the same place. True when a big piece comes off
static bool AddHole(CityBuilding& b, Vector3 w, float r) {
    const float side = w.z;
    FacadeHole* small = nullptr;
    for (auto& h : b.holes) {
        if (h.side == side && std::hypot(h.u - w.x, h.y - w.y) < std::max(h.r, r) * 0.9f + 0.25f) {
            const float was = h.r;
            h.r = std::min(kDM.facadeHoleMax, std::max(h.r, r) + 0.10f * r);
            return static_cast<int>(was / 0.45f) != static_cast<int>(h.r / 0.45f);
        }
        if (!small || h.r < small->r) small = &h;
    }
    const FacadeHole n{ w.x, w.y, side, r };
    if (static_cast<int>(b.holes.size()) < kDM.facadeHoles) b.holes.push_back(n);
    else if (small && small->r <= r * 1.5f) *small = n;
    return r > 0.45f;
}

// ============================================================================
// Damage
// ============================================================================

// Clients follow the state of the walls by themselves, but only the host brings a building down
void DeathmatchWorld::DamageBuilding(CityArena& arena, int idx, float dmg, int attackerId, Vector2 blownTo) {
    if (idx < 0 || idx >= static_cast<int>(arena.GetBuildings().size())) return;
    CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(idx)];
    if (b.state != CityBuildingState::Intact) return;
    if (!IsAuthority()) dmg = std::min(dmg, b.hp - 1.0f);
    b.fallHint = blownTo; // The last hit decides on which side it falls
    arena.ApplyBuildingDamage(idx, dmg, attackerId);
}

void DeathmatchWorld::GatlingOnFacade(CityArena& arena, int idx, Vector3 at, int attackerId) {
    CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(idx)];
    if (b.state != CityBuildingState::Intact) return;
    const float sec = b.height >= kDM.buildingTallThreshH ? kDM.gatlingBldgTallSec : (b.style == CityStyle::Containers ? kDM.gatlingBldgLowSec : kDM.gatlingBldgMedSec);
    HitFacade(arena, idx, at, kDM.facadeBulletHole, 1);
    DamageBuilding(arena, idx, b.maxHp * kDM.gatlingCooldown / sec, attackerId);
}

// Hole, shards of concrete and glass thrown back into the street
void DeathmatchWorld::HitFacade(CityArena& arena, int idx, Vector3 at, float r, int chunks) {
    if (idx < 0 || idx >= static_cast<int>(arena.GetBuildings().size())) return;
    CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(idx)];
    if (b.state != CityBuildingState::Intact) return;
    const Vector3 w = WallPoint(b, at), n = WallNormal(b, w.z);
    const bool big = AddHole(b, w, r);
    b.lastHit = at;
    if (std::min(Vector3DistanceSqr(at, viewEye_), Vector3DistanceSqr(at, GetPlayer().pos)) > kDM.facadeFxDist * kDM.facadeFxDist) return;

    auto rnd = [&](float lo, float hi) { return RngRange(rngState_, lo, hi); };
    const Vector3 t{ -n.z, 0.0f, n.x };
    const Vector3 from{ at.x + n.x * 0.35f, at.y, at.z + n.z * 0.35f };
    auto fly = [&](float out, float up) {
        const float s = rnd(-1.0f, 1.0f) * out * 0.6f, o = rnd(0.35f, 1.0f) * out;
        return Vector3{ n.x * o + t.x * s, rnd(-0.3f, 1.0f) * up, n.z * o + t.z * s };
    };
    const int glass = fxHigh_ ? 3 : 1;
    for (int i = 0; i < glass * chunks; ++i) AddParticle(ParticleKind::Spark, from, fly(8.0f, 5.0f), Color{ 196, 228, 250, 255 }, rnd(0.05f, 0.12f), rnd(0.5f, 1.2f), 0.0f);
    AddParticle(ParticleKind::Smoke, from, fly(3.0f, 1.5f), Color{ 160, 152, 142, 150 }, 0.35f + 0.25f * r, rnd(0.5f, 1.0f), 2.6f);
    const float floorY = arena.TerrainY(at.x + n.x * 2.0f, at.z + n.z * 2.0f);
    for (int i = 0; i < chunks; ++i) DropChunk(from, fly(6.5f, 4.0f), rnd(0.12f, 0.34f), floorY, b);
    if (big) {
        const float side = std::max(0.5f, r);
        for (int i = 0, k = fxHigh_ ? 3 : 1; i < k; ++i)
            DropChunk({ from.x + t.x * rnd(-side, side), from.y + rnd(-side, side) * 0.5f, from.z + t.z * rnd(-side, side) }, fly(3.5f, 2.0f), rnd(0.45f, 0.95f), floorY, b);
    }
}

void DeathmatchWorld::DropChunk(Vector3 pos, Vector3 vel, float size, float floorY, const CityBuilding& b) {
    if (static_cast<int>(debris_.size()) >= (fxHigh_ ? kDM.debrisMaxHigh : kDM.debrisMaxLow)) return;
    auto rnd = [&](float lo, float hi) { return RngRange(rngState_, lo, hi); };
    DmDebrisBlock db{};
    db.pos     = pos;
    db.vel     = vel;
    db.angVel  = { rnd(-9.0f, 9.0f), rnd(-9.0f, 9.0f), rnd(-9.0f, 9.0f) };
    db.size    = size;
    const auto g = static_cast<unsigned char>(rnd(92.0f, 150.0f));
    db.color   = b.style == CityStyle::Containers ? Color{ g, static_cast<unsigned char>(g * 0.62f), static_cast<unsigned char>(g * 0.45f), 255 }
                                                  : Color{ g, static_cast<unsigned char>(g * 0.96f), static_cast<unsigned char>(g * 0.90f), 255 };
    db.life    = rnd(2.2f, 4.2f);
    db.groundY = floorY - 0.4f + size * 0.5f;
    debris_.push_back(db);
}

void DeathmatchWorld::HitBuildingForTest(CityArena& arena, int idx, float& seconds, int& stages) {
    const Vector3 at = arena.GetBuildings()[static_cast<size_t>(idx)].PointToWorld(0.0f, 3.0f, arena.GetBuildings()[static_cast<size_t>(idx)].halfD);
    bool seen[3] = {};
    for (seconds = 0.0f; seconds < 20.0f; seconds += kDM.gatlingCooldown) {
        const CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(idx)];
        if (b.state != CityBuildingState::Intact) break;
        GatlingOnFacade(arena, idx, { at.x, at.y + RngRange(rngState_, -1.5f, 1.5f), at.z }, 0);
        UpdateFacade(arena, idx, kDM.gatlingCooldown);
        seen[std::clamp(b.stage, 0, 2)] = true;
    }
    stages = (seen[0] ? 1 : 0) + (seen[1] ? 1 : 0) + (seen[2] ? 1 : 0);
}

// A bot with nobody in sight picks a building on its way and fires at it until it falls
void DeathmatchWorld::PickBotWall(DmCar& car, const CityArena& arena, float dt) {
    car.aiWallTimer -= dt;
    auto ahead = [&](const CityBuilding& b, float minDot) {
        const Vector3 f = car.GetForward();
        const float dx = b.center.x - car.pos.x, dz = b.center.z - car.pos.z, l = std::max(1.0f, std::hypot(dx, dz));
        return b.state == CityBuildingState::Intact && l < kDM.gatlingRange && (dx * f.x + dz * f.z) / l > minDot;
    };
    const auto& all = arena.GetBuildings();
    // Somebody right behind this wall: shooting at it would look like seeing through it
    auto hides = [&](const CityBuilding& b) {
        const Vector2 p = b.ToLocal(car.pos.x, car.pos.z);
        for (const auto& o : cars_) {
            if (o.id == car.id || !o.alive || o.ghostTimer > 0.0f || b.DistanceTo(o.pos.x, o.pos.z) > kDM.aiWallClear) continue;
            const Vector2 q = b.ToLocal(o.pos.x, o.pos.z);
            float t0 = 0.0f, t1 = 1.0f;
            for (int k = 0; k < 2; ++k) {
                const float a = k ? p.y : p.x, d = (k ? q.y : q.x) - a, h = (k ? b.halfD : b.halfW) + 1.5f;
                if (std::fabs(d) < 0.001f) { if (std::fabs(a) > h) t1 = -1.0f; continue; }
                const float u = (-h - a) / d, v = (h - a) / d;
                t0 = std::max(t0, std::min(u, v)); t1 = std::min(t1, std::max(u, v));
            }
            if (t0 <= t1) return true;
        }
        return false;
    };
    const bool wrecker = car.temper == DmTemper::Demolisher; // Would rather bring the city down on people than shoot at them
    if ((car.aimbotHasTarget && !(wrecker && car.aiWall >= 0)) || car.aiToCarrier || arena.RelativeY(car.pos) < -2.0f) { car.aiWall = -1; return; }
    if (car.aiWall >= 0) {
        if (car.aiWallTimer > 0.0f && ahead(all[static_cast<size_t>(car.aiWall)], 0.1f) && !hides(all[static_cast<size_t>(car.aiWall)])) return;
        car.aiWall = -1;
        car.aiWallTimer = kDM.aiWallRest * RngRange(rngState_, 0.5f, 1.5f) * (wrecker ? 0.4f : 1.0f);
        return;
    }
    if (car.aiWallTimer > 0.0f) return;
    float best = 1e9f;
    for (const auto& b : all) {
        if (!ahead(b, 0.80f) || hides(b)) continue;
        float d = b.DistanceTo(car.pos.x, car.pos.z) + 40.0f * std::max(0.0f, b.hp) / b.maxHp; // A wounded one first
        if (wrecker) for (const auto& o : cars_) if (o.id != car.id && o.alive && b.DistanceTo(o.pos.x, o.pos.z) < b.FallLength()) d -= 35.0f; // Somebody within reach of the fall
        if (d < best) { best = d; car.aiWall = b.id; }
    }
    car.aiWallTimer = car.aiWall >= 0 ? kDM.aiWallHold : 0.5f;
}

// ============================================================================
// Three states: damaged, gutted, then the collapse
// ============================================================================

void DeathmatchWorld::UpdateFacade(CityArena& arena, int idx, float dt) {
    CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(idx)];
    const float frac = b.hp / std::max(1.0f, b.maxHp);
    const int   want = frac <= kDM.facadeGuttedFrac ? 2 : (frac <= kDM.facadeDamagedFrac ? 1 : 0);
    auto rnd = [&](float lo, float hi) { return RngRange(rngState_, lo, hi); };
    const bool near = std::min(Vector3DistanceSqr(b.center, viewEye_), Vector3DistanceSqr(b.center, GetPlayer().pos)) < kDM.facadeFireDist * kDM.facadeFireDist;

    if (want > b.stage) {
        b.stage = want;
        // The corner of the roof closest to the shots comes off, then the upper floors behind it
        if (b.style != CityStyle::Containers && b.height > 9.0f) {
            if (b.biteSize <= 0.0f) {
                const Vector2 l = b.ToLocal(b.lastHit.x, b.lastHit.z);
                b.biteX = l.x >= 0.0f ? b.halfW : -b.halfW;
                b.biteZ = l.y >= 0.0f ? b.halfD : -b.halfD;
            }
            const float half = std::min(b.halfW, b.halfD);
            b.biteSize = half * (want == 2 ? 1.05f : 0.55f);
            b.biteY    = b.height - std::clamp(b.height * (want == 2 ? 0.34f : 0.15f), 3.4f, want == 2 ? 16.0f : 7.5f);
            if (near) {
                const float  floorY = arena.TerrainY(b.lastHit.x, b.lastHit.z);
                const Vector3 c = b.PointToWorld(b.biteX * 0.9f, 0.5f * (b.biteY + b.height), b.biteZ * 0.9f);
                const Vector3 o = Vector3Normalize({ c.x - b.center.x, 0.0f, c.z - b.center.z });
                for (int i = 0, k = (want == 2 ? 16 : 9) / (fxHigh_ ? 1 : 2); i < k; ++i)
                    DropChunk({ c.x + rnd(-2.0f, 2.0f), c.y + rnd(-2.0f, 2.0f), c.z + rnd(-2.0f, 2.0f) }, { o.x * rnd(2.0f, 9.0f) + rnd(-3.0f, 3.0f), rnd(-2.0f, 5.0f), o.z * rnd(2.0f, 9.0f) + rnd(-3.0f, 3.0f) }, rnd(0.8f, 2.2f), floorY, b);
                for (int i = 0; i < 12; ++i)
                    AddParticle(ParticleKind::Smoke, { c.x + rnd(-3.0f, 3.0f), c.y + rnd(-2.0f, 2.0f), c.z + rnd(-3.0f, 3.0f) }, { o.x * rnd(1.0f, 6.0f), rnd(-5.0f, 1.0f), o.z * rnd(1.0f, 6.0f) }, Color{ 150, 144, 136, 190 }, rnd(1.3f, 2.6f), rnd(1.2f, 2.4f), 2.0f);
                audioEvents_.chainExplosion = true;
                AddShakeFrom(b.lastHit, 0.35f);
            }
        }
    }
    if (b.stage < 2 || !near || b.holes.empty()) return;

    // Gutted: fire in the holes, black smoke above
    b.fxTimer -= dt;
    if (b.fxTimer > 0.0f || particles_.size() > (fxHigh_ ? 820u : 420u)) return;
    b.fxTimer = fxHigh_ ? rnd(0.06f, 0.14f) : rnd(0.16f, 0.30f);
    const FacadeHole& h = b.holes[RngNext(rngState_) % b.holes.size()];
    const Vector3 n = WallNormal(b, h.side);
    Vector3 p = h.side < 1.5f ? b.PointToWorld(h.side < 0.5f ? b.halfW : -b.halfW, h.y, h.u) : b.PointToWorld(h.u, h.y, h.side < 2.5f ? b.halfD : -b.halfD);
    p.x += n.x * 0.3f; p.z += n.z * 0.3f;
    const float s = std::clamp(h.r, 0.5f, 1.8f);
    AddParticle(ParticleKind::Fire,  p, { n.x * rnd(0.3f, 1.4f), rnd(2.0f, 4.5f), n.z * rnd(0.3f, 1.4f) }, Color{ 255, 140, 44, 255 }, 0.55f * s, rnd(0.35f, 0.7f), 0.6f);
    AddParticle(ParticleKind::Smoke, { p.x, p.y + 0.8f, p.z }, { n.x * rnd(0.4f, 1.6f) + 0.8f, rnd(3.0f, 6.0f), n.z * rnd(0.4f, 1.6f) }, Color{ 38, 36, 38, 190 }, 0.8f * s, rnd(1.6f, 2.8f), 2.2f);
}

} // namespace game