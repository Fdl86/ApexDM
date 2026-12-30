// Life of the city during a match: pedestrians, nitro and near misses, wrecking balls, mad tanker, collapses
#include "deathmatch.h"
#include "city_mesh.h"
#include "city_plan.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace game {

namespace {

constexpr float kWalkHalf = 45.3f; // Pavement around a block, from its centre

Vector3 Dir2D(float x, float z, Vector3 fallback) {
    const float l = std::hypot(x, z);
    return l > 0.001f ? Vector3{ x / l, 0.0f, z / l } : fallback;
}

// Point of the walk around a block, relative to its centre in the plan
Vector2 WalkPoint(float s, float h) {
    s = std::fmod(std::fmod(s, 8.0f * h) + 8.0f * h, 8.0f * h);
    const int   side = std::min(3, static_cast<int>(s / (2.0f * h)));
    const float t = s - 2.0f * h * static_cast<float>(side) - h;
    if (side == 0) return { t, -h };
    if (side == 1) return { h, t };
    if (side == 2) return { -t, h };
    return { -h, -t };
}

float WalkFrom(float x, float z, float h) { // Closest point of the same walk
    const bool  onZ = std::fabs(z) >= std::fabs(x);
    const int   side = onZ ? (z < 0.0f ? 0 : 2) : (x > 0.0f ? 1 : 3);
    const float t = std::clamp(side == 0 ? x : (side == 1 ? z : (side == 2 ? -x : -z)), -h, h * 0.999f);
    return 2.0f * h * static_cast<float>(side) + h + t;
}

} // namespace

// ============================================================================
// Light and weather
// ============================================================================

float DmSky::Power(uint32_t seed) const {
    if (black <= 0.0f) return 1.0f;
    const float left = (0.10f + 0.80f * static_cast<float>((seed * 2654435761u) >> 20 & 0xFFFu) / 4095.0f - black) / 0.10f;
    if (left >= 1.0f || left <= 0.0f) return left >= 1.0f ? 1.0f : 0.0f;
    const uint32_t h = (static_cast<uint32_t>(time * 19.0f) * 73856093u) ^ (seed * 19349663u);
    return ((h >> 7) & 3u) == 0u ? 0.10f : 0.35f + 0.65f * left; // Tubes flickering before they die
}

DmSky DeathmatchWorld::GetSky() const {
    auto ease = [](float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
    DmSky s;
    s.time = matchTime_;
    s.day  = ambiance_ == DmAmbiance::Sunny ? 1.0f : 0.0f;
    s.dusk = ambiance_ == DmAmbiance::Dusk ? 1.0f : 0.0f;
    s.rain = s.wet = ambiance_ == DmAmbiance::NeonRain ? 1.0f : 0.0f;
    if (ambiance_ == DmAmbiance::Dynamic) {
        // Day, dusk, night, dawn: share of the day, then of the low sun, at each moment of the cycle
        struct Key { float at, day, dusk; };
        static const Key keys[] = { { 0.00f, 1, 0 }, { 0.28f, 1, 0 }, { 0.38f, 0, 1 }, { 0.45f, 0, 1 }, { 0.54f, 0, 0 }, { 0.84f, 0, 0 }, { 0.91f, 0, 1 }, { 0.94f, 0, 1 }, { 1.00f, 1, 0 } };
        const float t = std::fmod(skyClock_ / kDM.skyCycleSec, 1.0f);
        for (size_t i = 0; i + 1 < std::size(keys); ++i) {
            if (t < keys[i].at || t > keys[i + 1].at) continue;
            const float k = ease((t - keys[i].at) / (keys[i + 1].at - keys[i].at));
            s.day  = keys[i].day  + (keys[i + 1].day  - keys[i].day)  * k;
            s.dusk = keys[i].dusk + (keys[i + 1].dusk - keys[i].dusk) * k;
            break;
        }
        const float r = std::fmod(skyClock_, kDM.rainPeriodSec) - 0.45f * kDM.rainPeriodSec;
        s.rain = ease(std::min(r, kDM.rainDurationSec - r) / kDM.rainFadeSec);
        s.wet  = std::max(s.rain, r > 0.0f ? ease(r / kDM.rainFadeSec) * ease((kDM.rainDurationSec + kDM.rainDrySec - r) / kDM.rainDrySec) : 0.0f);
    }
    if (const float k = 0.78f * GetStrikeDark(); k > 0.0f) { s.day *= 1.0f - k; s.dusk *= 1.0f - k; } // The sky goes dark under an orbital strike
    s.night = std::max(0.0f, 1.0f - s.day - s.dusk);
    if (blackoutTimer_ > 0.0f) {
        s.black = std::min(ease((kDM.blackoutDuration - blackoutTimer_) / kDM.blackoutFadeIn), ease(blackoutTimer_ / kDM.blackoutFadeOut));
        s.day *= 1.0f - s.black; s.dusk *= 1.0f - s.black; s.night *= 1.0f - s.black;
    }
    return s;
}

// ============================================================================
// Pedestrians
// ============================================================================

void DeathmatchWorld::SpawnPedestrians(const CityArena& arena) {
    peds_.assign(arena.GetCity() == DmCity::TestGrid ? 60u : static_cast<size_t>(kDM.pedCount), DmPedestrian{});
    for (auto& p : peds_) PlacePedestrian(p, arena, 0.0f);
}

bool DeathmatchWorld::PlacePedestrian(DmPedestrian& p, const CityArena& arena, float minCarDist) {
    for (int tries = 0; tries < 12; ++tries) {
        p.bx   = static_cast<int>(RngNext(rngState_) % 9u);
        p.bz   = static_cast<int>(RngNext(rngState_) % 9u);
        p.lane = RngRange(rngState_, 0.0f, 1.4f);
        const float h = kWalkHalf - p.lane;
        p.s = RngRange(rngState_, 0.0f, 8.0f * h);
        const Vector2 w = WalkPoint(p.s, h);
        const float   u = CityArena::BlockCenterCoord(p.bx) + w.x, v = CityArena::BlockCenterCoord(p.bz) + w.y;
        if (arena.SurfaceAt(u, v) != CityArena::Surface::Paving) continue;
        const Vector3 at = arena.ToWorld(u, v, kPavingY);
        bool close = false;
        for (const auto& c : cars_) close = close || (minCarDist > 0.0f && Vector3Distance(c.pos, at) < minCarDist);
        for (const auto& b : arena.GetBuildings()) close = close || (b.state != CityBuildingState::Rubble && b.DistanceTo(at.x, at.z) < 0.2f);
        if (close) continue;
        p.state = PedState::Walk;
        p.pos   = p.netPos = at;
        p.vel   = p.off = { 0, 0, 0 };
        p.pitch = p.spin = 0.0f;
        p.way   = (RngNext(rngState_) & 1u) ? 1 : -1;
        p.speed = kDM.pedWalkSpeed * RngRange(rngState_, 0.75f, 1.25f);
        p.carId = -1;
        p.resting = false;
        return true;
    }
    p.state = PedState::Hidden;
    p.timer = 2.0f;
    return false;
}

void DeathmatchWorld::BackToPavement(DmPedestrian& p, const CityArena& arena) {
    const Vector2 q = arena.ToPlan(p.pos.x, p.pos.z);
    p.bx = std::clamp(static_cast<int>(std::floor((q.x + kDM.arenaHalfExtent) / kDM.blockSize)), 0, 8);
    p.bz = std::clamp(static_cast<int>(std::floor((q.y + kDM.arenaHalfExtent) / kDM.blockSize)), 0, 8);
    const float   h = kWalkHalf - p.lane;
    p.s = WalkFrom(q.x - CityArena::BlockCenterCoord(p.bx), q.y - CityArena::BlockCenterCoord(p.bz), h);
    const Vector2 w = WalkPoint(p.s, h);
    p.off   = Vector3Subtract(p.pos, arena.ToWorld(CityArena::BlockCenterCoord(p.bx) + w.x, CityArena::BlockCenterCoord(p.bz) + w.y, kPavingY));
    p.off.y = 0.0f;
    p.state = PedState::Walk;
}

void DeathmatchWorld::FrightenPeds(Vector3 from, float radius) {
    if (!IsAuthority()) return;
    for (auto& p : peds_) {
        if (p.state > PedState::Panic || Vector3DistanceSqr(p.pos, from) > radius * radius) continue;
        if (const float far = Vector3Distance(GetPlayer().pos, p.pos); p.state == PedState::Walk && far < 45.0f) audioEvents_.PedCry(false, static_cast<int>(&p - peds_.data()), p.pos, far);
        p.dir   = Dir2D(p.pos.x - from.x + RngRange(rngState_, -3.0f, 3.0f), p.pos.z - from.z + RngRange(rngState_, -3.0f, 3.0f), p.dir);
        p.state = PedState::Panic;
        p.timer = RngRange(rngState_, 3.0f, 5.5f);
    }
}

void DeathmatchWorld::ThrowPed(DmPedestrian& p, Vector3 vel) {
    p.state   = PedState::Flying;
    p.vel     = vel;
    p.spin    = RngRange(rngState_, 5.0f, 12.0f) * ((RngNext(rngState_) & 1u) ? 1.0f : -1.0f);
    p.timer   = 7.0f;
    p.carId   = -1;
    p.resting = false;
    p.pos.y  += 0.3f;
}

// Throws off every pedestrian of a car beyond the first 'keep'
void DeathmatchWorld::ReleasePeds(int carId, int keep, Vector3 vel) {
    int left = 0;
    for (auto& p : peds_) {
        if (p.state != PedState::Impaled || p.carId != carId) continue;
        if (left < keep) { p.slot = left++; continue; }
        const float a = RngRange(rngState_, 0.0f, 2.0f * PI), sp = RngRange(rngState_, 2.0f, 7.0f);
        ThrowPed(p, { vel.x + std::cos(a) * sp, vel.y + RngRange(rngState_, 3.0f, 8.0f), vel.z + std::sin(a) * sp });
        p.predict = 1.0f;
    }
    if (carId >= 0 && carId < static_cast<int>(cars_.size())) cars_[static_cast<size_t>(carId)].skewered = left;
}

// Cars against pedestrians. A client shows the hits of its own car at once, the host confirms them
void DeathmatchWorld::HitPeds(CityArena& arena) {
    (void)arena;
    for (auto& c : cars_) {
        if (!c.alive || (!IsAuthority() && !c.isPlayer)) continue;
        const float speed = std::hypot(c.vel.x, c.vel.z);
        if (speed < kDM.pedHitMinSpeed) continue;
        const Vector3 f = c.GetForward(), r = c.GetRight();
        for (auto& p : peds_) {
            if (p.state > PedState::Panic || p.predict > 0.0f) continue;
            const Vector3 d = Vector3Subtract(p.pos, c.pos);
            if (std::fabs(d.y) > 1.8f || d.x * d.x + d.z * d.z > 12.0f) continue;
            const float lz = d.x * f.x + d.z * f.z, lx = d.x * r.x + d.z * r.z;
            if (std::fabs(lx) > 1.35f || lz > 2.9f || lz < -2.5f) continue;

            p.predict = IsAuthority() ? 0.0f : 1.0f;
            if (const float far = Vector3Distance(GetPlayer().pos, p.pos); far < 70.0f) audioEvents_.PedCry(true, static_cast<int>(&p - peds_.data()), p.pos, far);
            if (c.id == localPlayerIdx_ && !attractMode_) { ++playerPedHits_; playerPedHitPower_ = std::clamp((speed - kDM.pedHitMinSpeed) / 34.0f, 0.0f, 1.0f); }
            for (int k = 0; k < (blood_ ? 14 : 5); ++k) {
                AddParticle(blood_ ? ParticleKind::Casing : ParticleKind::Smoke, { p.pos.x, p.pos.y + 1.0f, p.pos.z },
                            { c.vel.x * 0.4f + RngRange(rngState_, -3.5f, 3.5f), RngRange(rngState_, 1.0f, 5.0f), c.vel.z * 0.4f + RngRange(rngState_, -3.5f, 3.5f) },
                            blood_ ? Color{ 168, 14, 18, 255 } : Color{ 196, 188, 176, 120 }, blood_ ? RngRange(rngState_, 0.07f, 0.16f) : 0.30f, blood_ ? 1.3f : 0.5f, 1.4f);
                if (blood_ && !particles_.empty()) particles_.back().groundY = c.groundY;
            }
            if (c.HasSpikes() && lz > 0.8f && c.forwardSpeed > 0.0f && c.skewered < kDM.skewerMax) {
                p.state = PedState::Impaled;
                p.carId = c.id;
                p.slot  = c.skewered++;
                p.vel   = { 0, 0, 0 };
            } else {
                const float side = RngRange(rngState_, -0.25f, 0.25f);
                ThrowPed(p, { c.vel.x * 0.85f + r.x * speed * side, 4.0f + 0.16f * speed, c.vel.z * 0.85f + r.z * speed * side });
            }
            if (IsAuthority()) c.score += static_cast<int>(std::lround(static_cast<float>(kDM.ptsPed) * c.GetPointsMult()));
        }
    }
}

void DeathmatchWorld::UpdatePedestrians(CityArena& arena, float dt) {
    if (peds_.empty() || dt <= 0.0f) return;
    HitPeds(arena);

    // A violent shock throws off half of the skewer
    if (prevCarVel_.size() == cars_.size()) {
        for (auto& c : cars_) {
            const Vector3 was = prevCarVel_[static_cast<size_t>(c.id)];
            const float   lost = std::hypot(was.x, was.z) - std::hypot(c.vel.x, c.vel.z);
            const bool    jumped = prevCars_.size() == cars_.size() && Vector3Distance(prevCars_[static_cast<size_t>(c.id)].pos, c.pos) > 5.0f; // Put back on the road
            if (c.alive && c.skewered > 0 && lost > kDM.skewerShake && !jumped && (IsAuthority() || c.isPlayer)) ReleasePeds(c.id, c.skewered / 2, Vector3Scale(was, 0.6f));
        }
    }
    prevCarVel_.clear();
    for (const auto& c : cars_) prevCarVel_.push_back(c.vel);

    int onCar[32] = {};
    for (size_t i = 0; i < peds_.size(); ++i) {
        DmPedestrian& p = peds_[i];
        const bool thinks = (tick_ + i) % 12u == 0u;
        p.predict = std::max(0.0f, p.predict - dt);

        if (p.state == PedState::Impaled) {
            if (p.carId < 0 || p.carId >= static_cast<int>(cars_.size()) || !cars_[static_cast<size_t>(p.carId)].alive) { ThrowPed(p, { 0, 6, 0 }); continue; }
            const DmCar& c = cars_[static_cast<size_t>(p.carId)];
            const Vector3 f = c.GetForward();
            p.pos  = { c.pos.x + f.x * 2.4f, c.pos.y + 0.8f, c.pos.z + f.z * 2.4f };
            p.vel  = c.vel;
            p.slot = onCar[p.carId]++;
            continue;
        }
        if (p.state == PedState::Flying) {
            p.timer -= dt;
            if (!p.resting) {
                p.vel.y -= 20.0f * dt;
                p.pos    = Vector3Add(p.pos, Vector3Scale(p.vel, dt));
                p.pitch += p.spin * dt;
                const CityArenaSample s = arena.SampleGroundAndWalls(p.pos, 0.35f, p.pos.y);
                if (s.hitWall) { // Bounces off the walls too
                    const Vector3 n = Dir2D(s.wallPush.x, s.wallPush.z, { 0, 0, 1 });
                    const float into = p.vel.x * n.x + p.vel.z * n.z;
                    if (into < 0.0f) { p.vel.x -= 1.5f * into * n.x; p.vel.z -= 1.5f * into * n.z; }
                    p.pos = Vector3Add(p.pos, s.wallPush);
                }
                if ((tick_ + i) % 6u == 0u && p.pos.y < s.groundY + 2.5f && std::hypot(p.vel.x, p.vel.z) > 6.0f) arena.KnockLightProps(p.pos, 1.3f, Vector3Scale(p.vel, 0.5f));
                if (p.pos.y <= s.groundY + 0.15f && p.vel.y < 0.0f) {
                    p.pos.y = s.groundY + 0.15f;
                    const bool stop = std::fabs(p.vel.y) < 3.0f && std::hypot(p.vel.x, p.vel.z) < 2.5f;
                    p.vel  = { p.vel.x * 0.62f, -p.vel.y * 0.45f, p.vel.z * 0.62f };
                    p.spin *= 0.7f;
                    if (stop) { p.resting = true; p.vel = { 0, 0, 0 }; p.pitch = PI * 0.5f; }
                }
            }
            if (p.timer <= 0.0f) { p.state = PedState::Hidden; p.timer = kDM.pedRespawnSec * RngRange(rngState_, 0.7f, 1.3f); p.vel = { 0, 0, 0 }; }
            continue;
        }
        if (!IsAuthority()) { // The host decides: only smooth what it sends
            if (p.state == PedState::Hidden) continue;
            const Vector3 to = Vector3Subtract(p.netPos, p.pos);
            const float   d  = std::hypot(to.x, to.z);
            const Vector3 was = p.pos;
            p.pos = (d > 12.0f) ? p.netPos : Vector3Lerp(p.pos, { p.netPos.x, p.pos.y, p.netPos.z }, std::min(1.0f, 7.0f * dt));
            p.pos.y = arena.TerrainY(p.pos.x, p.pos.z) + kPavingY;
            p.vel = (d > 12.0f) ? Vector3{ 0, 0, 0 } : Vector3Scale(Vector3Subtract(p.pos, was), 1.0f / dt);
            if (std::hypot(p.vel.x, p.vel.z) > 0.4f) p.yaw += std::remainder(std::atan2(p.vel.x, p.vel.z) - p.yaw, 2.0f * PI) * std::min(1.0f, 10.0f * dt);
            continue;
        }
        if (p.state == PedState::Hidden) {
            p.timer -= dt;
            if (p.timer <= 0.0f) PlacePedestrian(p, arena, 60.0f);
            continue;
        }

        // A car heading for them: they jump aside, out of its way
        if (thinks) {
            for (const auto& c : cars_) {
                const float dx = p.pos.x - c.pos.x, dz = p.pos.z - c.pos.z, sp = std::hypot(c.vel.x, c.vel.z), d = std::hypot(dx, dz);
                if (!c.alive || sp < 7.0f || d > std::min(kDM.pedFearRadius, 4.0f + 0.75f * sp) || std::fabs(p.pos.y - c.pos.y) > 3.0f) continue;
                const float ahead = (dx * c.vel.x + dz * c.vel.z) / sp, across = (dx * c.vel.z - dz * c.vel.x) / sp;
                if (ahead < -2.0f || std::fabs(across) > 6.0f) continue;
                if (const float far = Vector3Distance(GetPlayer().pos, p.pos); p.state == PedState::Walk && d < 20.0f && far < 45.0f) audioEvents_.PedCry(false, static_cast<int>(i), p.pos, far);
                if (i % 5u < 3u) { // Most of them lose their head: they run straight ahead of the car, or freeze
                    if (p.state == PedState::Walk) p.dir = (i % 5u == 0u) ? Vector3{ 0, 0, 0 } : Dir2D(c.vel.x + RngRange(rngState_, -0.25f, 0.25f) * sp, c.vel.z + RngRange(rngState_, -0.25f, 0.25f) * sp, p.dir);
                    p.state = PedState::Panic;
                    p.timer = RngRange(rngState_, 1.5f, 3.0f);
                    continue;
                }
                const float k = across >= 0.0f ? 1.0f : -1.0f;
                p.dir   = Dir2D(k * c.vel.z / sp + 0.35f * c.vel.x / sp, -k * c.vel.x / sp + 0.35f * c.vel.z / sp, p.dir);
                p.state = PedState::Panic;
                p.timer = RngRange(rngState_, 2.0f, 4.0f);
            }
        }

        const Vector3 was = p.pos;
        if (p.state == PedState::Panic) {
            p.timer -= dt;
            Vector3 next = Vector3Add(p.pos, Vector3Scale(p.dir, kDM.pedRunSpeed * dt));
            const CityArenaSample s = arena.SampleGroundAndWalls(next, 0.45f, p.pos.y);
            if (s.hitWall) {
                next = Vector3Add(next, s.wallPush);
                const Vector3 n = Dir2D(s.wallPush.x, s.wallPush.z, p.dir);
                const float into = p.dir.x * n.x + p.dir.z * n.z;
                if (into < 0.0f) p.dir = Dir2D(p.dir.x - into * n.x, p.dir.z - into * n.z, { n.z, 0.0f, -n.x }); // Along the wall
            }
            const Vector2 q = arena.ToPlan(next.x, next.z);
            if (s.inWater || arena.SurfaceAt(q.x, q.y) == CityArena::Surface::Void || !arena.InsideArena(next, 3.0f) || std::fabs(s.groundY - p.pos.y) > 1.2f) {
                next  = p.pos;
                p.dir = Dir2D(-p.dir.x + 0.4f * p.dir.z, -p.dir.z - 0.4f * p.dir.x, p.dir);
            } else {
                next.y = std::max(s.groundY, arena.TerrainY(next.x, next.z) + (arena.SurfaceAt(q.x, q.y) == CityArena::Surface::Asphalt ? 0.0f : kPavingY));
            }
            p.pos = next;
            if (p.timer <= 0.0f) BackToPavement(p, arena);
        } else {
            const float h = kWalkHalf - p.lane, cu = CityArena::BlockCenterCoord(p.bx), cv = CityArena::BlockCenterCoord(p.bz);
            const float offLen = std::hypot(p.off.x, p.off.z);
            if (offLen > 0.05f) p.off = Vector3Scale(p.off, std::max(0.0f, 1.0f - 1.8f * p.speed * dt / offLen));
            else {
                p.off = { 0, 0, 0 };
                if (thinks) {
                    const Vector2 a = WalkPoint(p.s + static_cast<float>(p.way) * 1.2f, h);
                    if (arena.SurfaceAt(cu + a.x, cv + a.y) != CityArena::Surface::Paving) p.way = -p.way;
                }
                p.s += static_cast<float>(p.way) * p.speed * dt;
            }
            const Vector2 w = WalkPoint(p.s, h);
            p.pos = Vector3Add(arena.ToWorld(cu + w.x, cv + w.y, kPavingY), p.off);
            if (offLen > 0.05f) p.pos.y = arena.TerrainY(p.pos.x, p.pos.z) + kPavingY;
        }
        p.vel = Vector3Scale(Vector3Subtract(p.pos, was), 1.0f / dt);
        if (std::hypot(p.vel.x, p.vel.z) > 0.3f) p.yaw += std::remainder(std::atan2(p.vel.x, p.vel.z) - p.yaw, 2.0f * PI) * std::min(1.0f, 9.0f * dt);
    }
    for (auto& c : cars_) c.skewered = std::min(kDM.skewerMax, onCar[c.id & 31]);
}

NetDmPedPacket DeathmatchWorld::BuildPedPacket() {
    NetDmPedPacket k{};
    if (peds_.empty()) return k;
    if (pedCursor_ >= peds_.size()) pedCursor_ = 0;
    k.first = static_cast<uint16_t>(pedCursor_);
    k.count = static_cast<uint16_t>(std::min<size_t>(kPedsPerPacket, peds_.size() - pedCursor_));
    auto q = [](float v) { return static_cast<int16_t>(std::clamp(std::lround(v * 40.0f), -32000L, 32000L)); };
    for (int i = 0; i < k.count; ++i) {
        const DmPedestrian& p = peds_[pedCursor_ + static_cast<size_t>(i)];
        k.e[i].x = q(p.pos.x); k.e[i].z = q(p.pos.z);
        k.e[i].state = static_cast<uint8_t>(static_cast<int>(p.state) | (std::clamp(p.carId, 0, 15) << 3));
    }
    pedCursor_ += k.count;
    return k;
}

void DeathmatchWorld::ApplyPedPacket(const NetDmPedPacket& pkt) {
    if (!isMultiplayer_ || isHost_) return;
    for (int i = 0; i < std::min<int>(pkt.count, kPedsPerPacket); ++i) {
        const size_t idx = static_cast<size_t>(pkt.first) + static_cast<size_t>(i);
        const int    st  = pkt.e[i].state & 7, car = (pkt.e[i].state >> 3) & 15;
        if (idx >= peds_.size() || st > static_cast<int>(PedState::Hidden)) continue;
        DmPedestrian& p = peds_[idx];
        const PedState now = static_cast<PedState>(st);
        p.netPos = { pkt.e[i].x / 40.0f, p.pos.y, pkt.e[i].z / 40.0f };
        if (p.predict > 0.0f && now != p.state) continue; // Seen here first: the host will soon agree
        if (now == p.state && (now != PedState::Impaled || car == p.carId)) continue;
        if (now == PedState::Impaled) {
            if (car >= static_cast<int>(cars_.size()) || !cars_[static_cast<size_t>(car)].alive) continue;
            p.carId = car;
        } else if (now == PedState::Flying) {
            if (p.state == PedState::Hidden) continue; // Already picked up here
            Vector3 v{ 0.0f, 7.0f, 0.0f };
            for (const auto& c : cars_) if (Vector3Distance(c.pos, p.pos) < 9.0f) v = { c.vel.x * 0.85f, 5.0f + 0.15f * std::hypot(c.vel.x, c.vel.z), c.vel.z * 0.85f };
            ThrowPed(p, v);
            continue;
        } else if (p.state >= PedState::Impaled) { // Back in the city, somewhere else
            p.pos = p.netPos; p.pos.y = city_ ? city_->TerrainY(p.pos.x, p.pos.z) + kPavingY : 0.0f;
            p.pitch = 0.0f; p.vel = { 0, 0, 0 };
        }
        p.state = now;
    }
}

// ============================================================================
// Nitro and near misses
// ============================================================================

void DeathmatchWorld::UpdateNitro(DmCar& car, bool wanted, float dt) {
    // Harpoon: asked for by the nitro key, even with an empty gauge, then it waits for a car within reach
    if (car.archetype == DmArchetype::ArmoredMuscle && city_ && !car.isRemoteHuman) {
        car.hookArm = (wanted && AbilityReady(car)) ? kDM.hookArmSec : std::max(0.0f, car.hookArm - dt);
        if (car.hookArm > 0.0f && AbilityReady(car)) ShootHook(car, *city_);
    }
    if (overdriveTimer_ > 0.0f) car.nitro = 1.0f;
    if (!wanted || car.empTimer > 0.0f || car.nitro <= 0.0f) car.nitroOn = false;
    else if (!car.nitroOn && car.nitro >= kDM.nitroMinStart) {
        car.nitroOn = true;
        if (car.isPlayer) audioEvents_.nitroStart = true;
    }
    car.nitro = std::clamp(car.nitro + (car.nitroOn ? -kDM.nitroDrainPerSec : kDM.nitroRegenPerSec * kDM.archetypes[static_cast<int>(car.archetype)].nitroGain) * dt, 0.0f, 1.0f);
}

// The longer the drift, the faster the gauge fills
void DeathmatchWorld::UpdateDrift(DmCar& car, float dt) {
    const bool sliding = car.driftAmount > kDM.driftMinAmount && std::hypot(car.vel.x, car.vel.z) > kDM.driftMinSpeed && !car.airborne &&
                         car.wallTimer <= 0.0f && car.hitCooldown <= 0.0f && car.empTimer <= 0.0f && car.flipTimer <= 0.0f;
    car.driftHold = sliding ? 0.35f : std::max(0.0f, car.driftHold - dt);
    if (car.driftHold <= 0.0f || car.wallTimer > 0.0f) { car.driftTime = car.driftHold = 0.0f; return; }
    if (!sliding) return;
    const float was = car.driftTime;
    car.driftTime += dt;
    if (car.driftTime < kDM.driftDelay) return;
    const float gain = std::min(kDM.driftNitroMax, kDM.driftNitroPerSec + 0.08f * (car.driftTime - kDM.driftDelay));
    car.nitro = std::min(1.0f, car.nitro + gain * kDM.archetypes[static_cast<int>(car.archetype)].nitroGain * dt);
    if (car.isPlayer && !attractMode_ && was < kDM.driftDelay) audioEvents_.nearMiss = true;
}

void DeathmatchWorld::UpdateNearMiss(DmCar& car, const CityArena& arena, float dt) {
    car.nearMissCd    = std::max(0.0f, car.nearMissCd - dt);
    car.nearMissFlash = std::max(0.0f, car.nearMissFlash - dt);
    if (car.hitCooldown > 0.0f) { car.nearMissCd = std::max(car.nearMissCd, 0.5f); return; } // Touched: not a near miss
    const float speed = std::hypot(car.vel.x, car.vel.z);
    if (speed < kDM.nearMissMinSpeed || car.airborne) return;
    const float gain = std::clamp(speed / 48.0f, 0.6f, 1.2f) * kDM.archetypes[static_cast<int>(car.archetype)].nitroGain;

    if (car.nearMissCd <= 0.0f) {
        const Vector3 f = car.GetForward(), r = car.GetRight();
        auto brushes = [&](Vector3 pos, Vector3 vel, float contact) {
            const float dx = pos.x - car.pos.x, dz = pos.z - car.pos.z;
            if (std::fabs(pos.y - car.pos.y) > 2.5f || std::hypot(vel.x - car.vel.x, vel.z - car.vel.z) < 14.0f) return false;
            const float side = std::fabs(dx * r.x + dz * r.z);
            return std::fabs(dx * f.x + dz * f.z) < 1.2f && side > contact && side < contact + kDM.nearMissCarGap;
        };
        bool hit = false;
        for (const auto& o : cars_) hit = hit || (o.alive && o.id != car.id && brushes(o.pos, o.vel, 3.8f));
        for (const auto& u : traffic_) hit = hit || (u.alive && !u.isDrone && brushes(u.pos, { std::sin(u.yaw) * u.speed, 0.0f, std::cos(u.yaw) * u.speed }, u.isTanker ? 4.6f : 3.6f));
        if (hit) {
            car.nitro = std::min(1.0f, car.nitro + kDM.nearMissCarNitro * gain);
            car.nearMissCd    = kDM.nearMissCooldown;
            car.nearMissFlash = 1.0f;
            if (car.isPlayer && !attractMode_) audioEvents_.nearMiss = true;
        }
    }
    // Skimming along a wall without touching it
    if ((tick_ + static_cast<uint32_t>(car.id)) % 4u == 0u && car.wallTimer <= 0.0f &&
        arena.SampleGroundAndWalls(car.pos, kDM.carRadius + kDM.nearMissWallGap, car.pos.y).hitWall) {
        car.nitro = std::min(1.0f, car.nitro + kDM.nearMissWallPerSec * gain * dt * 4.0f);
        car.nearMissFlash = std::max(car.nearMissFlash, 0.35f);
    }
}

// ============================================================================
// Cranes and wrecking balls
// ============================================================================

bool DeathmatchWorld::BallTargetFor(const DmCar& shooter, const CityArena& arena, Vector3& outPos) const {
    const Vector3 f = shooter.GetForward(), eye{ shooter.pos.x, shooter.pos.y + 1.55f, shooter.pos.z };
    for (const auto& b : balls_) {
        if (b.state != DmWreckingBall::State::Hanging) continue;
        const Vector3 at{ b.pos.x, b.pos.y + 0.6f, b.pos.z }, to = Vector3Subtract(at, eye);
        const float   d = std::hypot(to.x, to.z);
        if (d < 4.0f || Vector3Length(to) > kDM.gatlingRange - 2.0f || (to.x * f.x + to.z * f.z) / d < 0.985f) continue; // Aimed at on purpose
        float hd = 0.0f; int hb = -1;
        if (arena.RaycastLOS(eye, at, hd, hb)) continue;
        outPos = at;
        return true;
    }
    return false;
}

// Ball or cable crossed by a bullet
int DeathmatchWorld::BallOnRay(Vector3 origin, Vector3 dir, float maxDist, const CityArena& arena, float& outDist) const {
    int found = -1;
    const auto& cranes = arena.GetCranes();
    for (size_t i = 0; i < balls_.size() && i < cranes.size(); ++i) {
        const DmWreckingBall& b = balls_[i];
        if (b.state != DmWreckingBall::State::Hanging) continue;
        const float hl = std::max(0.05f, dir.x * dir.x + dir.z * dir.z);
        const float t  = ((b.pos.x - origin.x) * dir.x + (b.pos.z - origin.z) * dir.z) / hl;
        if (t <= 0.0f || t >= maxDist) continue;
        const Vector3 p = Vector3Add(origin, Vector3Scale(dir, t));
        const float   side = std::hypot(p.x - b.pos.x, p.z - b.pos.z);
        const bool    ball = side < kDM.craneBallRadius && std::fabs(p.y - b.pos.y) < kDM.craneBallRadius;
        const bool    cable = side < 0.8f && p.y > b.pos.y && p.y < cranes[i].mast.y + cranes[i].mastH;
        if (ball || cable) { found = static_cast<int>(i); maxDist = outDist = t; }
    }
    return found;
}

void DeathmatchWorld::DamageBall(int craneId, float dmg, int carId, CityArena& arena) {
    if (!IsAuthority() || craneId < 0 || craneId >= static_cast<int>(balls_.size())) return;
    DmWreckingBall& b = balls_[static_cast<size_t>(craneId)];
    if (b.state != DmWreckingBall::State::Hanging) return;
    b.hp -= dmg;
    if (b.hp > 0.0f) return;
    DropCrane(craneId, carId, PickBallHeading(craneId, arena), arena);
}

// Free road ahead of a ball, in metres: buildings, walls and steps stop it
static float BallClearance(const CityArena& arena, Vector3 from, float heading, float maxDist) {
    const float R = kDM.craneBallRadius, dx = std::sin(heading), dz = std::cos(heading);
    float y = arena.TerrainY(from.x, from.z);
    for (float d = 2.0f; d <= maxDist; d += 2.0f) {
        const Vector3 p{ from.x + dx * d, y, from.z + dz * d };
        const CityArenaSample s = arena.SampleGroundAndWalls(p, R + 0.8f, y);
        if (s.hitWall || s.inWater || std::fabs(s.groundY - y) > 1.3f) return d - 2.0f;
        y = s.groundY;
    }
    return maxDist;
}

// Any clear way out: avenue, crossroads, square. Never towards a building
float DeathmatchWorld::PickBallHeading(int craneId, const CityArena& arena) {
    const Vector3 from = arena.GetCranes()[static_cast<size_t>(craneId)].ball;
    const float   turn = RngRange(rngState_, 0.0f, 2.0f * PI);
    float best = turn, bestD = -1.0f, open[36];
    int   n = 0;
    for (int k = 0; k < 36; ++k) {
        const float h = turn + 2.0f * PI * static_cast<float>(k) / 36.0f, d = BallClearance(arena, from, h, 60.0f);
        if (d > bestD) { bestD = d; best = h; }
        if (d >= 46.0f) open[n++] = h;
    }
    const float h = n > 0 ? open[RngNext(rngState_) % static_cast<uint32_t>(n)] : best;
    return std::remainder(h, 2.0f * PI);
}

void DeathmatchWorld::DropCrane(int craneId, int carId, float heading, CityArena& arena) {
    if (craneId < 0 || craneId >= static_cast<int>(std::min(balls_.size(), arena.GetCranes().size()))) return;
    DmWreckingBall& b = balls_[static_cast<size_t>(craneId)];
    if (b.state != DmWreckingBall::State::Hanging) return;
    b.state   = DmWreckingBall::State::Falling;
    b.ownerId = carId;
    b.heading = heading;
    b.vel     = { 0, 0, 0 };
    b.speed   = 26.0f;
    b.hitMask = 0u;
    EmitSparks({ b.pos.x, b.pos.y + 2.4f, b.pos.z }, 16, Color{ 255, 214, 120, 255 });
    if (Vector3Distance(GetPlayer().pos, b.pos) < 140.0f) audioEvents_.ballDrop = true;
    if (carId == localPlayerIdx_ && !attractMode_ && announcerTimer_ <= 0.0f) PushAnnouncer("BOULE LACHEE !", "ATTENTION, ELLE ROULE", Color{ 255, 186, 42, 255 }, 1.6f);
    if (isMultiplayer_ && isHost_) {
        NetDmEventPacket ev{};
        ev.kind     = static_cast<uint8_t>(DmNetEventKind::CraneDrop);
        ev.actorId  = (carId >= 0) ? static_cast<uint8_t>(carId) : 255;
        ev.targetId = craneId;
        ev.px       = heading;
        outgoingEvents_.push_back(ev);
    }
}

void DeathmatchWorld::UpdateCranes(CityArena& arena, float dt) {
    const auto& cranes = arena.GetCranes();
    if (dt <= 0.0f) return;
    for (size_t i = 0; i < balls_.size() && i < cranes.size(); ++i) {
        DmWreckingBall& b = balls_[i];
        const CityCrane& cr = cranes[i];
        const CityBuilding& home = arena.GetBuildings()[static_cast<size_t>(cr.buildingIdx)];
        if (b.state == DmWreckingBall::State::Hanging) {
            if (home.state != CityBuildingState::Intact && IsAuthority()) DropCrane(static_cast<int>(i), home.lastAttackerId, PickBallHeading(static_cast<int>(i), arena), arena);
            continue;
        }
        if (b.state == DmWreckingBall::State::Gone) {
            b.timer -= dt;
            if (b.timer <= 0.0f && home.state == CityBuildingState::Intact) { b = DmWreckingBall{}; b.hp = kDM.craneCableHp; b.pos = cr.ball; }
            continue;
        }
        const float R = kDM.craneBallRadius;
        if (b.state == DmWreckingBall::State::Falling) {
            b.vel.y -= 30.0f * dt;
            b.pos.y += b.vel.y * dt;
            const float floorY = arena.TerrainY(b.pos.x, b.pos.z) + R;
            if (b.pos.y <= floorY) {
                b.pos.y = floorY;
                b.state = DmWreckingBall::State::Rolling;
                b.timer = 5.5f;
                AddShakeFrom(b.pos, 0.9f);
                if (Vector3Distance(GetPlayer().pos, b.pos) < 160.0f) audioEvents_.ballHit = true;
                FrightenPeds(b.pos, 45.0f);
                for (int k = 0; k < 26; ++k) {
                    const float a = 2.0f * PI * static_cast<float>(k) / 26.0f;
                    AddParticle(ParticleKind::Smoke, { b.pos.x + std::cos(a) * 2.0f, b.pos.y - R + 0.4f, b.pos.z + std::sin(a) * 2.0f }, { std::cos(a) * 9.0f, 1.0f, std::sin(a) * 9.0f },
                                Color{ 150, 144, 136, 190 }, 0.9f, 1.2f, 2.0f);
                }
            }
        } else {
            // Rolls straight on, and bends its way before a building
            b.timer -= dt;
            b.speed = std::max(0.0f, b.speed - 3.2f * dt);
            const float look = 5.0f + 0.5f * b.speed;
            if (BallClearance(arena, b.pos, b.heading, look) < look) {
                float turn = 0.0f, bestD = -1.0f;
                for (int k = 1; k <= 17; ++k) for (float sd : { 1.0f, -1.0f }) {
                    if (bestD >= look) break;
                    const float d = BallClearance(arena, b.pos, b.heading + sd * 0.175f * static_cast<float>(k), look);
                    if (d > bestD + 0.5f) { bestD = d; turn = sd * 0.175f * static_cast<float>(k); }
                }
                const float step = 3.2f * dt;
                b.heading += std::clamp(turn, -step, step);
                b.speed    = std::max(0.0f, b.speed - 6.0f * dt); // Scrubs some speed in the bend
            }
            Vector3 next{ b.pos.x + std::sin(b.heading) * b.speed * dt, b.pos.y - R, b.pos.z + std::cos(b.heading) * b.speed * dt };
            const CityArenaSample s = arena.SampleGroundAndWalls(next, R, b.pos.y - R);
            if (s.hitWall && b.speed > 1.0f) { // Glances off, the building stays unharmed
                const Vector3 n = Dir2D(s.wallPush.x, s.wallPush.z, { -std::sin(b.heading), 0.0f, -std::cos(b.heading) });
                Vector3 v{ std::sin(b.heading), 0.0f, std::cos(b.heading) };
                const float into = v.x * n.x + v.z * n.z;
                if (into < 0.0f) { v.x -= 2.0f * into * n.x; v.z -= 2.0f * into * n.z; b.heading = std::atan2(v.x, v.z); b.speed *= 1.0f + 0.55f * into; }
                next = Vector3{ b.pos.x, b.pos.y - R, b.pos.z };
                EmitSparks({ b.pos.x - n.x * R, b.pos.y, b.pos.z - n.z * R }, 8, Color{ 255, 214, 120, 255 });
                audioEvents_.ballHit = audioEvents_.ballHit || Vector3Distance(GetPlayer().pos, b.pos) < 120.0f;
            }
            const Vector3 at{ next.x, std::max(s.groundY, arena.TerrainY(next.x, next.z) - 8.0f) + R, next.z };
            b.vel  = Vector3Scale(Vector3Subtract(at, b.pos), 1.0f / dt);
            b.pos  = at;
            b.roll += b.speed * dt / R;
            if (b.timer <= 0.0f || b.speed <= 0.5f) {
                b.state = DmWreckingBall::State::Gone;
                b.timer = kDM.craneRepairSec;
                b.vel   = { 0, 0, 0 };
                for (int k = 0; k < 10; ++k) AddParticle(ParticleKind::Smoke, b.pos, { RngRange(rngState_, -4.0f, 4.0f), RngRange(rngState_, 1.0f, 4.0f), RngRange(rngState_, -4.0f, 4.0f) }, Color{ 150, 144, 136, 190 }, 1.6f, 1.2f, 1.5f);
                continue;
            }
        }
        arena.KnockLightProps(b.pos, R + 0.8f, b.vel);
        for (auto& p : peds_) {
            if (p.state > PedState::Panic || !IsAuthority() || Vector3Distance(p.pos, { b.pos.x, b.pos.y - R, b.pos.z }) > R + 0.6f) continue;
            ThrowPed(p, { b.vel.x * 0.9f, 7.0f, b.vel.z * 0.9f });
        }
        if (!IsAuthority()) continue;
        envCode_ = kWeaponBall;
        for (auto& u : traffic_) if (u.alive && Vector3Distance(u.pos, b.pos) < R + 2.6f) DamageTraffic(u, 200.0f, b.ownerId, arena);
        for (size_t k = 0; k < arena.GetExplosiveProps().size(); ++k) {
            if (arena.GetExplosiveProps()[k].state == ExplosivePropState::Intact && Vector3Distance(arena.GetExplosiveProps()[k].pos, b.pos) < R + 2.5f) arena.DamageExplosiveProp(static_cast<int>(k), 999.0f, b.ownerId);
        }
        for (auto& c : cars_) {
            if (!c.alive || (b.hitMask & (1u << c.id)) != 0u || Vector3Distance({ c.pos.x, c.pos.y + 1.0f, c.pos.z }, b.pos) > R + 1.9f) continue;
            b.hitMask |= 1u << c.id;
            const Vector3 n = Dir2D(c.pos.x - b.pos.x, c.pos.z - b.pos.z, { 0, 0, 1 });
            if (c.invulnTimer <= 0.0f) ApplyImpulse(c, Vector3Add(Vector3Scale(n, 14.0f), Vector3Scale({ b.vel.x, 0.0f, b.vel.z }, 0.6f)));
            ApplyDamageToCar(c, kDM.craneBallDmg, b.ownerId, DmWeaponKind::None, arena, n, true);
            b.speed *= 0.85f;
        }
        envCode_ = 0;
    }
}

// ============================================================================
// Mad tanker
// ============================================================================

void DeathmatchWorld::DamageTraffic(DmTrafficUnit& u, float dmg, int byCarId, CityArena& arena) {
    if (!u.alive) return;
    u.hp -= dmg;
    if (u.hp > 0.0f) return;
    if (u.isTanker) ExplodeTanker(u, byCarId, arena);
    else if (u.convoy == 2) ExplodeConvoy(byCarId, arena);
    else            DestroyTrafficUnit(u, byCarId);
}

// Comes from time to time, honks, then drives away if nobody stops it
void DeathmatchWorld::UpdateTanker(DmTrafficUnit& u, CityArena& arena, float dt) {
    if (!IsAuthority()) { if (!u.alive) u.respawnTimer = std::max(0.0f, u.respawnTimer - dt); return; }
    if (u.carrier) { // Comes with its event only, leaves like the convoy: never under the eyes of a player
        if (!u.alive || (u.life -= dt) > 0.0f) return;
        for (const auto& c : cars_) if (c.human && c.alive && Vector3Distance(c.pos, u.pos) < 90.0f) return;
        u.alive = false;
        return;
    }
    if (!u.alive) {
        u.respawnTimer -= dt;
        if (u.respawnTimer > 0.0f || overtimeActive_) return;
        PlaceTrafficUnit(u, arena, 110.0f);
        u.life = kDM.tankerLife;
        audioEvents_.tankerHorn = true;
        if (!attractMode_) PushAnnouncer("CITERNE FOLLE !", "FAITES-LA SAUTER AU BON ENDROIT", Color{ 255, 138, 32, 255 }, 3.0f);
        return;
    }
    u.life -= dt;
    if (u.life <= 0.0f && Vector3Distance(GetPlayer().pos, u.pos) > 60.0f) { u.alive = false; u.respawnTimer = kDM.tankerPeriodSec - kDM.tankerLife; }
    if (RngNext(rngState_) % 1400u == 0u && Vector3Distance(GetPlayer().pos, u.pos) < 120.0f) audioEvents_.tankerHorn = true;
}

void DeathmatchWorld::ExplodeTanker(DmTrafficUnit& u, int byCarId, CityArena& arena) {
    if (!u.alive && IsAuthority()) return;
    u.alive = false;
    u.hp    = 0.0f;
    u.respawnTimer = IsAuthority() ? kDM.tankerPeriodSec : 1.5f;
    const Vector3 at = u.pos;
    AddExplosionFx(at, kDM.tankerBlastRadius, Color{ 255, 138, 32, 255 }, 26);
    for (int k = 0; k < 6; ++k) { // Burning fuel all around
        const float a = 2.0f * PI * static_cast<float>(k) / 6.0f, r = RngRange(rngState_, 7.0f, 14.0f);
        AddExplosionFx({ at.x + std::cos(a) * r, at.y + 0.5f, at.z + std::sin(a) * r }, 10.0f, Color{ 255, 108, 30, 255 }, 4);
    }
    AddShakeFrom(at, 1.0f);
    audioEvents_.explosion = audioEvents_.chainExplosion = true;
    if (!IsAuthority()) return;
    if (isMultiplayer_) {
        NetDmEventPacket ev{};
        ev.kind    = static_cast<uint8_t>(DmNetEventKind::TankerExploded);
        ev.targetId = u.id;
        ev.actorId = (byCarId >= 0) ? static_cast<uint8_t>(byCarId) : 255;
        ev.px = at.x; ev.py = at.y; ev.pz = at.z;
        outgoingEvents_.push_back(ev);
    }
    if (byCarId >= 0 && byCarId < static_cast<int>(cars_.size())) {
        DmCar& c = cars_[static_cast<size_t>(byCarId)];
        const int pts = static_cast<int>(std::lround(static_cast<float>(kDM.ptsTanker) * c.GetPointsMult()));
        c.score += pts;
        ++c.trafficKills;
        if (c.isPlayer && !attractMode_ && !u.carrier) PushAnnouncer("CITERNE PULVERISEE !", "+" + std::to_string(pts) + " PTS", Color{ 255, 138, 32, 255 }, 1.8f);
    }
    const uint8_t before = envCode_;
    envCode_ = kWeaponTanker;
    ApplySplashDamage(at, kDM.tankerBlastRadius, kDM.tankerBlastDmg, kDM.tankerBlastBldgDmg, byCarId, DmWeaponKind::Rockets, arena, true);
    envCode_ = before;
    if (!u.carrier) return;
    StartCityEvent(DmCityEvent::TankerLoot, at); // After the blast: the weapon lies where the tanker was
    TellCityEvent(DmCityEvent::TankerLoot, at, byCarId);
    if (byCarId == localPlayerIdx_ && !attractMode_) PushAnnouncer("CITERNE EN OR PILLEE !", "+" + std::to_string(static_cast<int>(std::lround(static_cast<float>(kDM.ptsTanker) * cars_[static_cast<size_t>(byCarId)].GetPointsMult()))) + " PTS, RAMASSEZ LA FRAPPE ORBITALE", Color{ 255, 214, 52, 255 }, 2.4f);
}

// ============================================================================
// Collapses
// ============================================================================

void DeathmatchWorld::UpdateCollapse(CityArena& arena, int idx, float dt) {
    CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(idx)];
    const bool near = std::min(Vector3Distance(GetPlayer().pos, b.center), Vector3Distance(viewEye_, b.center)) < 260.0f;
    if (!b.collapseTold) {
        b.collapseTold = true;
        if (b.collapseDelay < 0.0f) b.collapseDelay = RngRange(rngState_, kDM.trembleMinSec, kDM.trembleMaxSec);
        b.collapseTimer = -b.collapseDelay;
        if (std::hypot(b.fallDir.x, b.fallDir.y) < 0.5f) { // Eaten away at its foot: towards the side that was hit
            const float a = static_cast<float>(b.seed % 628u) * 0.01f;
            Vector3 d{ std::cos(a), 0.0f, std::sin(a) };
            if (std::hypot(b.fallHint.x, b.fallHint.y) > 0.5f) d = Dir2D(b.fallHint.x, b.fallHint.y, d); // Rockets and blasts push it over: it falls on whoever hides behind
            else if (b.lastAttackerId >= 0 && b.lastAttackerId < static_cast<int>(cars_.size())) {
                const Vector3 p = cars_[static_cast<size_t>(b.lastAttackerId)].pos;
                d = Dir2D(p.x - b.center.x, p.z - b.center.z, d);
            }
            b.fallDir = { d.x, d.z };
        }
        if (near) audioEvents_.buildingTremble = true;
        if (isMultiplayer_ && isHost_) {
            NetDmEventPacket ev{};
            ev.kind     = static_cast<uint8_t>(DmNetEventKind::BuildingCollapsed);
            ev.actorId  = (b.lastAttackerId >= 0) ? static_cast<uint8_t>(b.lastAttackerId) : 255;
            ev.targetId = idx;
            ev.flags    = static_cast<uint8_t>(b.chainDepth);
            ev.points   = static_cast<int16_t>(std::lround(b.collapseDelay * 1000.0f)); // Same shaking time on every machine
            ev.px = b.center.x; ev.py = std::atan2(b.fallDir.x, b.fallDir.y); ev.pz = b.center.z;
            outgoingEvents_.push_back(ev);
        }
        if (b.lastAttackerId >= 0 && b.lastAttackerId < static_cast<int>(cars_.size())) ++cars_[static_cast<size_t>(b.lastAttackerId)].buildingsCollapsed;
        FrightenPeds(b.center, 70.0f);
    }

    const float was = b.collapseTimer;
    b.collapseTimer += dt;
    if (b.collapseTimer < 0.0f) { // Still standing: plaster and glass come off, dust at the foot, the ground hums
        if (!near) return;
        const float k = 1.0f + b.collapseTimer / std::max(0.1f, b.collapseDelay);
        if ((tick_ % 12u) == 0u) AddShakeFrom(b.center, 0.10f + 0.16f * k);
        if ((tick_ % 7u) == 0u && RngRange(rngState_, 0.0f, 1.0f) < 0.35f + 0.6f * k && static_cast<int>(debris_.size()) < (fxHigh_ ? kDM.debrisMaxHigh : kDM.debrisMaxLow) - 40) {
            float len = 0.0f, half = 0.0f; // Pieces of cornice come down where the rest is about to land
            b.FallRect(len, half);
            const float h = RngRange(rngState_, 0.45f, 0.95f) * b.height, drop = std::sqrt(2.0f * h / 22.0f), to = RngRange(rngState_, 0.35f, 0.95f) * len, si = RngRange(rngState_, -0.8f, 0.8f) * half;
            const float edge = len - b.FallLength();
            const Vector3 from{ b.center.x + b.fallDir.x * edge - b.fallDir.y * si, b.center.y + h, b.center.z + b.fallDir.y * edge + b.fallDir.x * si };
            DmDebrisBlock db{};
            db.pos     = from;
            db.vel     = { b.fallDir.x * std::max(0.0f, to - edge) / drop, 0.0f, b.fallDir.y * std::max(0.0f, to - edge) / drop };
            db.groundY = arena.TerrainY(from.x + db.vel.x * drop, from.z + db.vel.z * drop);
            db.angVel  = { RngRange(rngState_, -6.0f, 6.0f), RngRange(rngState_, -6.0f, 6.0f), RngRange(rngState_, -6.0f, 6.0f) };
            db.size    = RngRange(rngState_, 0.35f, 1.1f);
            db.color   = Color{ 120, 114, 108, 255 };
            db.life    = drop + 2.5f;
            debris_.push_back(db);
        }
        if (particles_.size() < 900 && RngNext(rngState_) % 100u < 22u + static_cast<uint32_t>(40.0f * k)) {
            const bool onW = (RngNext(rngState_) & 1u) != 0u, low = (RngNext(rngState_) & 1u) != 0u;
            const float s = (RngNext(rngState_) & 1u) ? 1.0f : -1.0f, h = low ? 0.8f : RngRange(rngState_, 0.2f, 1.0f) * b.height;
            const Vector3 p = b.PointToWorld(onW ? s * b.halfW : RngRange(rngState_, -b.halfW, b.halfW), h, onW ? RngRange(rngState_, -b.halfD, b.halfD) : s * b.halfD);
            const Vector3 o = Dir2D(p.x - b.center.x, p.z - b.center.z, { 0, 0, 1 });
            if (low) AddParticle(ParticleKind::Smoke, p, { o.x * 3.0f, 1.2f, o.z * 3.0f }, Color{ 146, 142, 138, 150 }, RngRange(rngState_, 1.0f, 2.2f), 1.4f, 1.6f);
            else     AddParticle(ParticleKind::Spark, p, { o.x * 2.5f, -1.0f, o.z * 2.5f }, Color{ 196, 200, 206, 255 }, RngRange(rngState_, 0.08f, 0.20f), 1.8f, 0.0f);
        }
        return;
    }
    if (was < 0.0f) {
        if (near) audioEvents_.buildingCollapse = true;
        if (GetPlayer().id == b.lastAttackerId) {
            postFx_.hitstopTimer = kDM.hitstopCollapseSec;
            const bool chain = b.chainDepth > 0;
            PushAnnouncer(chain ? "EFFET DOMINO !" : "DEMOLITION !", chain ? "L'IMMEUBLE VOISIN TOMBE AUSSI" : "IMMEUBLE DETRUIT", Color{ 255, 198, 42, 255 });
        }
    }
    const float now = b.collapseTimer, t = std::clamp(now / kDM.collapseDur, 0.0f, 1.0f);
    b.yOffset = -b.height * 0.92f * t * t; // Height of the walls for the bullets and the cars
    auto passes = [&](float at) { return was < at && now >= at; };
    auto rnd = [&](float lo, float hi) { return RngRange(rngState_, lo, hi); };

    // 1. Charges at the base, one after the other
    for (int k = 0; k < 6; ++k) {
        if (!passes(0.02f + 0.075f * static_cast<float>(k)) || !near) continue;
        const float side = (k & 1) ? 1.0f : -1.0f, u = (static_cast<float>(k / 2) - 1.0f) * 0.75f;
        const Vector3 p = b.PointToWorld(b.halfW * (k < 3 ? u : side), 2.2f, b.halfD * (k < 3 ? side : u));
        AddExplosionFx(p, 10.0f, Color{ 255, 170, 66, 255 }, 3);
        AddShakeFrom(b.center, 0.5f + 0.08f * static_cast<float>(k));
        if ((k & 1) == 0) audioEvents_.chainExplosion = true;
    }
    if (near && particles_.size() < (fxHigh_ ? 1450u : 950u)) {
        // 2. Glass rain while the facades bend
        if (now > 0.25f && now < 2.0f) {
            for (int k = 0; k < 2; ++k) {
                const bool onW = (RngNext(rngState_) & 1u) != 0u;
                const float s = (RngNext(rngState_) & 1u) ? 1.0f : -1.0f, h = rnd(0.25f, 0.95f) * b.height * (1.0f - 0.7f * t);
                const Vector3 p = b.PointToWorld(onW ? s * b.halfW : rnd(-b.halfW, b.halfW), h, onW ? rnd(-b.halfD, b.halfD) : s * b.halfD);
                const Vector3 o = Dir2D(p.x - b.center.x, p.z - b.center.z, { 0, 0, 1 });
                AddParticle(ParticleKind::Spark, p, { o.x * rnd(2.0f, 8.0f) + b.fallDir.x * 6.0f, rnd(-3.0f, 2.0f), o.z * rnd(2.0f, 8.0f) + b.fallDir.y * 6.0f }, Color{ 190, 226, 255, 255 }, rnd(0.07f, 0.16f), rnd(0.9f, 1.9f), 0.0f);
            }
        }
        // 3. Dust boiling at the base and along the fall
        for (int more = (tick_ & 1u) == 0u ? 1 : (fxHigh_ ? 2 : 0); more > 0; --more) {
            const float along = rnd(0.0f, 1.0f) * std::clamp((now - 1.0f) / 1.4f, 0.0f, 1.0f) * b.FallLength();
            Vector3 p = b.PointToWorld(rnd(-b.halfW, b.halfW), 1.2f, rnd(-b.halfD, b.halfD));
            p.x += b.fallDir.x * along; p.z += b.fallDir.y * along;
            AddParticle(ParticleKind::Smoke, p, { rnd(-6.0f, 6.0f), rnd(2.0f, 8.0f), rnd(-6.0f, 6.0f) }, Color{ 138, 136, 134, 190 }, rnd(2.4f, 4.6f), rnd(1.6f, 2.6f) * (fxHigh_ ? 1.6f : 1.0f), 1.8f);
        }
    }
    // 4. The top reaches the street: dust wave rushing between the buildings, blocks thrown around
    if (passes(kDM.collapseLandStart + 0.35f) && near) {
        const float reach = 0.5f * b.FallLength();
        const Vector3 c{ b.center.x + b.fallDir.x * reach, b.center.y + 1.6f, b.center.z + b.fallDir.y * reach };
        for (int k = 0; k < 64; ++k) {
            const float a = 2.0f * PI * static_cast<float>(k) / 64.0f, sp = rnd(15.0f, 27.0f);
            AddParticle(ParticleKind::Smoke, { c.x + std::cos(a) * (b.halfW + 1.0f), c.y + rnd(-0.6f, 1.6f), c.z + std::sin(a) * (b.halfW + 1.0f) },
                        { std::cos(a) * sp, rnd(0.2f, 1.8f), std::sin(a) * sp }, Color{ 150, 145, 138, 205 }, rnd(2.4f, 4.4f), rnd(2.0f, 3.6f), 2.4f);
        }
        for (int k = 0; k < 28 && static_cast<int>(debris_.size()) < (fxHigh_ ? kDM.debrisMaxHigh : kDM.debrisMaxLow); ++k) {
            DmDebrisBlock db{};
            const float a = rnd(0.0f, 2.0f * PI), sp = rnd(5.0f, 17.0f);
            db.pos     = { c.x + std::cos(a) * b.halfW * 0.6f, c.y + rnd(1.0f, 6.0f), c.z + std::sin(a) * b.halfW * 0.6f };
            db.vel     = { std::cos(a) * sp + b.fallDir.x * 6.0f, rnd(3.0f, 12.0f), std::sin(a) * sp + b.fallDir.y * 6.0f };
            db.groundY = arena.TerrainY(db.pos.x + db.vel.x * 0.9f, db.pos.z + db.vel.z * 0.9f); // Where it comes down
            db.angVel  = { rnd(-5.0f, 5.0f), rnd(-5.0f, 5.0f), rnd(-5.0f, 5.0f) };
            db.size    = rnd(0.9f, 2.6f);
            db.color   = Color{ 104, 102, 104, 255 };
            db.life    = rnd(2.5f, 4.5f);
            debris_.push_back(db);
        }
        if (fxHigh_) { // The cloud hangs over the ruins, a few fires burn under it, the ground stays grey
            for (int k = 0; k < 90; ++k) {
                const float to = rnd(-0.4f, 1.0f) * b.FallLength(), si = rnd(-1.0f, 1.0f) * b.halfW;
                const Vector3 p{ b.center.x + b.fallDir.x * to - b.fallDir.y * si, b.center.y + rnd(0.8f, 7.0f), b.center.z + b.fallDir.y * to + b.fallDir.x * si };
                const unsigned char g = static_cast<unsigned char>(rnd(112.0f, 152.0f));
                AddParticle(ParticleKind::Smoke, p, { rnd(-1.6f, 1.6f), rnd(0.5f, 2.6f), rnd(-1.6f, 1.6f) }, Color{ g, static_cast<unsigned char>(g - 4), static_cast<unsigned char>(g - 10), 150 }, rnd(3.0f, 6.0f), rnd(4.0f, 9.5f), 1.5f);
            }
            for (int k = 0; k < 5; ++k) {
                const float to = rnd(0.0f, 0.9f) * b.FallLength(), si = rnd(-0.8f, 0.8f) * b.halfW;
                const Vector3 p{ b.center.x + b.fallDir.x * to - b.fallDir.y * si, b.center.y + 0.8f, b.center.z + b.fallDir.y * to + b.fallDir.x * si };
                scorches_.push_back({ { p.x, arena.TerrainY(p.x, p.z) + 0.05f + 0.002f * static_cast<float>(k), p.z }, rnd(9.0f, 14.0f), rnd(45.0f, 70.0f), std::floor(rnd(0.0f, 29.0f)) });
            }
        }
        ThrowRuins(c, { b.fallDir.x, 0.0f, b.fallDir.y }, b.halfW + 4.0f, fxHigh_ ? 34 : 10);
        AddShakeFrom(c, 1.0f);
        arena.KnockLightProps(c, b.halfW + 8.0f, { b.fallDir.x * 8.0f, 0.0f, b.fallDir.y * 8.0f });
    }

    if (IsAuthority()) {
        // Crushed once: under the building, then under the part that falls into the street
        const bool under = now >= kDM.collapseCrushStart && now <= kDM.collapseCrushEnd, street = now >= kDM.collapseLandStart && now <= kDM.collapseCrushEnd;
        const float ex = b.halfW + kDM.collapseCrushPad, ez = b.halfD + kDM.collapseCrushPad;
        for (auto& c : cars_) {
            if (!under || !c.alive || c.invulnTimer > 0.0f || c.bulldozeTimer > 0.0f || (b.crushedMask & (1u << c.id)) != 0u || std::fabs(arena.RelativeY(c.pos)) > 4.5f) continue;
            const Vector2 l = b.ToLocal(c.pos.x, c.pos.z);
            if (!(std::fabs(l.x) <= ex && std::fabs(l.y) <= ez) && !(street && b.InFallZone(c.pos.x, c.pos.z, 1.0f))) continue;
            b.crushedMask |= (1u << c.id);
            ApplyDamageToCar(c, kDM.collapseCrushDmg, b.lastAttackerId, DmWeaponKind::None, arena, { 0, -1, 0 }, true, false, false);
        }
        for (auto& p : peds_) {
            if (street && p.state <= PedState::Panic && b.InFallZone(p.pos.x, p.pos.z, 1.0f)) ThrowPed(p, { b.fallDir.x * 12.0f, 8.0f, b.fallDir.y * 12.0f });
        }
        // Domino effect
        if (!b.neighboursHit && now >= kDM.collapseLandStart) {
            b.neighboursHit = true;
            auto& all = arena.GetBuildings();
            for (size_t i = 0; i < all.size() && b.height >= 24.0f; ++i) {
                CityBuilding& o = all[i];
                if (static_cast<int>(i) == idx || o.state != CityBuildingState::Intact || std::fabs(o.center.x - b.center.x) + std::fabs(o.center.z - b.center.z) > 160.0f) continue;
                bool hit = false;
                for (float s = 0.35f; s <= 1.0f && !hit; s += 0.1f) {
                    const float d = std::max(b.halfW, b.halfD) + s * b.FallLength();
                    hit = o.DistanceTo(b.center.x + b.fallDir.x * d, b.center.z + b.fallDir.y * d) < 0.45f * std::min(b.halfW, b.halfD);
                }
                if (!hit) continue;
                o.hp -= kDM.collapseNeighbourDmg;
                if (b.lastAttackerId >= 0) o.lastAttackerId = b.lastAttackerId;
                if (o.hp <= 0.0f && b.chainDepth + 1 >= kDM.collapseChainMax) o.hp = 1.0f; // End of the row
                if (o.hp <= 0.0f) arena.StartCollapse(static_cast<int>(i), b.lastAttackerId, b.fallDir, b.chainDepth + 1);
            }
        }
    }
    if (now >= kDM.collapseDur) {
        b.state   = CityBuildingState::Rubble;
        b.yOffset = 0.0f;
    }
}

} // namespace game
