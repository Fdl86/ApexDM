// Rare weapons: orbital strike (carried by the armoured convoy), hot potato, black hole, ghost
#include "deathmatch.h"
#include "city_mesh.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

namespace game {

static Vector3 FlatDir(float x, float z, Vector3 fallback) {
    const float l = std::hypot(x, z);
    return l > 0.001f ? Vector3{ x / l, 0.0f, z / l } : fallback;
}

// ============================================================================
// Orbital strike: twelve circles, the fire comes down two and a half seconds later
// ============================================================================

// Host or solo: half of the circles fall anywhere in the streets, the other half around opponents drawn at random
void DeathmatchWorld::StartStrike(int ownerId, const CityArena& arena) {
    std::vector<DmStrikeZone> zones;
    std::vector<float> when; // Impacts one after the other, in any order
    for (int k = 0; k < kDM.strikeZones; ++k) when.push_back(kDM.strikeWarnSec + kDM.strikeSpreadSec * static_cast<float>(k) / static_cast<float>(std::max(1, kDM.strikeZones - 1)));
    for (size_t k = when.size(); k > 1; --k) std::swap(when[k - 1], when[RngNext(rngState_) % k]);
    auto room = [&](Vector3 p) { // Distance to the closest circle already placed
        float d = 1e9f;
        for (const auto& z : zones) d = std::min(d, std::hypot(z.pos.x - p.x, z.pos.z - p.z));
        return d;
    };
    auto open = [&](Vector3 p) {
        if (!arena.InsideArena(p, 12.0f) || arena.GroundKindAt(p.x, p.z) != CityArena::Ground::Street) return false;
        if (overtimeActive_ && std::hypot(p.x, p.z) > overtimeRadius_) return false;
        return arena.BuildingAt({ p.x, p.y + 1.0f, p.z }, 1.0f, 1e9f) < 0;
    };
    auto place = [&](auto draw) { // A few draws: the first one clear of the others, or else the one with the most room
        Vector3 best{};
        float   bestRoom = -1.0f;
        for (int k = 0; k < 80 && bestRoom < 2.0f * kDM.strikeRadius + kDM.strikeGap; ++k) {
            Vector3 p = draw();
            p.y = arena.TerrainY(p.x, p.z);
            if (!open(p)) continue;
            const float r = room(p);
            if (r > bestRoom) { bestRoom = r; best = p; }
        }
        if (bestRoom >= 2.0f * kDM.strikeRadius) zones.push_back({ best, when[zones.size()], false });
    };

    std::vector<int> prey;
    for (const auto& c : cars_) if (c.id != ownerId && c.alive && arena.RelativeY(c.pos) > -3.0f) prey.push_back(c.id);
    for (size_t k = prey.size(); k > 1; --k) std::swap(prey[k - 1], prey[RngNext(rngState_) % k]);
    for (int k = 0; k < kDM.strikeOnCars && !prey.empty(); ++k) {
        const DmCar& c = cars_[static_cast<size_t>(prey[static_cast<size_t>(k) % prey.size()])];
        place([&] {
            const float a = RngRange(rngState_, 0.0f, 2.0f * PI), r = RngRange(rngState_, 0.0f, kDM.strikeAround), lead = RngRange(rngState_, kDM.strikeLeadMin, kDM.strikeLeadMax) * when[zones.size()];
            return Vector3{ c.pos.x + c.vel.x * lead + std::cos(a) * r, 0.0f, c.pos.z + c.vel.z * lead + std::sin(a) * r };
        });
    }
    const auto& nodes = arena.GetNavNodes();
    for (int guard = 0; guard < 3 * kDM.strikeZones && static_cast<int>(zones.size()) < kDM.strikeZones && !nodes.empty(); ++guard) {
        place([&] {
            const auto& n = nodes[RngNext(rngState_) % nodes.size()];
            if (n.neighbors.empty()) return n.pos;
            return Vector3Lerp(n.pos, nodes[static_cast<size_t>(n.neighbors[RngNext(rngState_) % n.neighbors.size()])].pos, RngRange(rngState_, 0.0f, 1.0f));
        });
    }
    if (zones.empty()) return;

    for (size_t k = 0; k < zones.size(); ++k) {
        AddStrikeZone(ownerId, static_cast<int>(k), zones[k].pos, zones[k].at);
        if (!isMultiplayer_) continue;
        NetDmEventPacket ev{};
        ev.kind     = static_cast<uint8_t>(DmNetEventKind::StrikeZone);
        ev.actorId  = ownerId >= 0 ? static_cast<uint8_t>(ownerId) : 255;
        ev.targetId = static_cast<int32_t>(k);
        ev.points   = static_cast<int16_t>(std::lround(zones[k].at * 1000.0f));
        ev.px = zones[k].pos.x; ev.py = zones[k].pos.y; ev.pz = zones[k].pos.z;
        outgoingEvents_.push_back(ev);
    }
}

// Every machine. The first circle starts the clock and raises the alarm
void DeathmatchWorld::AddStrikeZone(int ownerId, int index, Vector3 pos, float at) {
    if (index == 0) {
        strike_.clear();
        strikeTime_  = 0.0f;
        strikeOwner_ = ownerId;
        strikeFalls_ = 0;
        audioEvents_.strikeAlarm = true;
        FrightenPeds(GetPlayer().pos, 80.0f);
        if (!attractMode_) {
            const bool mine = ownerId == localPlayerIdx_;
            PushAnnouncer("FRAPPE ORBITALE !", mine || ownerId < 0 || ownerId >= static_cast<int>(cars_.size()) ? "QUITTEZ LES CERCLES ROUGES" : "PAR " + cars_[static_cast<size_t>(ownerId)].driverName, Color{ 255, 70, 44, 255 }, 2.6f);
        }
    }
    if (static_cast<int>(strike_.size()) < kDM.strikeZones) strike_.push_back({ pos, std::clamp(at, 0.0f, 10.0f), false });
}

bool DeathmatchWorld::InStrikeZone(const CityArena& arena, Vector3 pos, float pad, float* secondsLeft) const {
    if (arena.RelativeY(pos) < -3.0f) return false; // Tunnels protect
    bool in = false;
    for (const auto& z : strike_) {
        if (z.done || std::hypot(z.pos.x - pos.x, z.pos.z - pos.z) > kDM.strikeRadius + pad) continue;
        if (secondsLeft) *secondsLeft = in ? std::min(*secondsLeft, z.at - strikeTime_) : z.at - strikeTime_;
        in = true;
    }
    return in;
}

// 0..1: the sky darkens with the alarm and clears once the smoke has settled
float DeathmatchWorld::GetStrikeDark() const {
    if (strike_.empty()) return 0.0f;
    float last = 0.0f;
    for (const auto& z : strike_) last = std::max(last, z.at);
    const float k = std::min(std::clamp(strikeTime_ / 0.8f, 0.0f, 1.0f), std::clamp((last + kDM.strikeClearSec - strikeTime_) / 1.4f, 0.0f, 1.0f));
    return k * k * (3.0f - 2.0f * k);
}

void DeathmatchWorld::StrikeImpact(const DmStrikeZone& z, CityArena& arena) {
    const float R = kDM.strikeRadius;
    const Vector3 at{ z.pos.x, z.pos.y + 0.5f, z.pos.z };
    if (std::min(Vector3Distance(viewEye_, at), Vector3Distance(GetPlayer().pos, at)) < 260.0f) {
        AddExplosionFx(at, R * 1.15f, Color{ 255, 176, 84, 255 }, 8);
        DmShockwave ring{};
        ring.pos = { at.x, at.y + 1.2f, at.z }; ring.radius = 2.0f; ring.maxRadius = R * 2.2f; ring.color = Color{ 255, 120, 48, 255 }; ring.life = ring.maxLife = 0.8f;
        shockwaves_.push_back(ring);
        for (int k = 0; k < 16; ++k) { // The gas pours down the column
            const float h = 3.0f + 3.6f * static_cast<float>(k);
            AddParticle(ParticleKind::Fire, { at.x + RngRange(rngState_, -3.0f, 3.0f), at.y + h, at.z + RngRange(rngState_, -3.0f, 3.0f) }, { 0.0f, -14.0f, 0.0f }, Color{ 255, 150, 52, 255 }, RngRange(rngState_, 3.0f, 4.6f), 0.45f + 0.02f * static_cast<float>(k), 0.6f);
        }
        for (int k = 0; k < 14; ++k) { // Embers torn from the ground
            const float a = RngRange(rngState_, 0.0f, 2.0f * PI), sp = RngRange(rngState_, 6.0f, 16.0f);
            AddParticle(ParticleKind::Fire, { at.x + std::cos(a) * R * 0.5f, at.y + 0.5f, at.z + std::sin(a) * R * 0.5f }, { std::cos(a) * sp, RngRange(rngState_, 10.0f, 24.0f), std::sin(a) * sp }, Color{ 255, 140, 46, 255 },
                        RngRange(rngState_, 0.5f, 1.1f), RngRange(rngState_, 0.7f, 1.3f), 0.4f);
        }
        audioEvents_.strikeHit = true;
    }
    if (scorches_.size() >= 28) scorches_.erase(scorches_.begin());
    scorches_.push_back({ { z.pos.x, z.pos.y + 0.09f, z.pos.z }, R * 0.95f, 60.0f, std::floor(RngRange(rngState_, 0.0f, 29.0f)) });
    AddShakeFrom(at, 1.0f);
    arena.KnockLightProps(at, R, { 0.0f, 12.0f, 0.0f });
    if (!IsAuthority()) return;

    // Same rule as a falling building: the whole damage inside the circle, nothing at all outside
    for (auto& c : cars_) {
        if (!c.alive || arena.RelativeY(c.pos) < -3.0f || std::hypot(c.pos.x - at.x, c.pos.z - at.z) > R) continue;
        ApplyDamageToCar(c, kDM.strikeDmg, strikeOwner_, DmWeaponKind::OrbitalStrike, arena, { 0.0f, -1.0f, 0.0f });
    }
    for (auto& u : traffic_) if (u.alive && std::hypot(u.pos.x - at.x, u.pos.z - at.z) <= R) DamageTraffic(u, u.maxHp, strikeOwner_, arena);
    for (auto& p : peds_) {
        const float dx = p.pos.x - at.x, dz = p.pos.z - at.z;
        if (p.state <= PedState::Panic && std::hypot(dx, dz) <= R) { const Vector3 n = FlatDir(dx, dz, { 0, 0, 1 }); ThrowPed(p, { n.x * 12.0f, 14.0f, n.z * 12.0f }); }
    }
    for (auto& ep : arena.GetExplosiveProps()) {
        if (ep.state != ExplosivePropState::Intact || std::hypot(ep.pos.x - at.x, ep.pos.z - at.z) > R) continue;
        ep.hp = 0.0f; ep.state = ExplosivePropState::Fused; ep.fuseTimer = kDM.propChainDelay; ep.initiatorId = strikeOwner_;
    }
    if (strikeFalls_ >= kDM.strikeMaxFalls) return; // A few buildings only
    int   hit  = -1;
    float best = R * 0.8f;
    const auto& all = arena.GetBuildings();
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].state != CityBuildingState::Intact) continue;
        const float d = all[i].DistanceTo(at.x, at.z);
        if (d < best) { best = d; hit = static_cast<int>(i); }
    }
    if (hit < 0) return;
    ++strikeFalls_;
    const CityBuilding& b = all[static_cast<size_t>(hit)];
    const Vector3 over = FlatDir(at.x - b.center.x, at.z - b.center.z, { 0, 0, 1 }); // Its foot is gone: comes down on that side
    arena.StartCollapse(hit, strikeOwner_, { over.x, over.z }, 0);
}

void DeathmatchWorld::UpdateStrike(CityArena& arena, float dt) {
    if (strike_.empty()) return;
    strikeTime_ += dt;
    float last = 0.0f;
    for (size_t k = 0; k < strike_.size(); ++k) {
        last = std::max(last, strike_[k].at);
        if (strike_[k].done || strikeTime_ < strike_[k].at) continue;
        strike_[k].done = true;
        StrikeImpact(DmStrikeZone(strike_[k]), arena);
    }
    if (strikeTime_ < last) postFx_.shakeIntensity = std::max(postFx_.shakeIntensity, 0.05f + 0.10f * std::clamp(strikeTime_ / kDM.strikeWarnSec, 0.0f, 1.0f));
    if (strikeTime_ > last + kDM.strikeClearSec) strike_.clear();
}

// Bots: flat out when a circle is on them, brakes in front of one. They need time to understand, and some see nothing
bool DeathmatchWorld::BotFleesStrike(const DmCar& car, const CityArena& arena, float& maxSpeed) const {
    if (strike_.empty()) return false;
    const uint32_t h = (static_cast<uint32_t>(car.id) * 2654435761u) ^ (static_cast<uint32_t>(static_cast<int>(strike_[0].pos.x * 8.0f)) * 1597334677u); // One draw for each bot and strike
    const int d = std::clamp(difficulty_, 0, 2);
    if (static_cast<float>((h >> 8) & 0xFFu) / 256.0f > kDM.strikeBotSees[d]) return false; // Looks elsewhere
    if (strikeTime_ < kDM.strikeBotReact[d] * (0.7f + 0.6f * static_cast<float>((h >> 16) & 0xFFu) / 256.0f)) return false;
    if (InStrikeZone(arena, car.pos, 2.5f)) return true;
    if (arena.RelativeY(car.pos) < -3.0f) return false;
    const Vector3 f = car.GetForward();
    for (const auto& z : strike_) {
        if (z.done) continue;
        const float dx = z.pos.x - car.pos.x, dz = z.pos.z - car.pos.z, ahead = dx * f.x + dz * f.z, side = std::fabs(dx * f.z - dz * f.x);
        const float gap = ahead - kDM.strikeRadius - 4.0f;
        if (ahead < 0.0f || side > kDM.strikeRadius + 2.0f || gap > car.forwardSpeed * (z.at - strikeTime_)) continue;
        if (car.forwardSpeed * (z.at - strikeTime_) > ahead + kDM.strikeRadius + 6.0f) continue; // Through before it falls
        maxSpeed = std::min(maxSpeed, std::sqrt(std::max(0.0f, 2.0f * 30.0f * gap)));
    }
    return false;
}

// ============================================================================
// Hot potato: a bomb that changes car at every contact
// ============================================================================

// Opponent it sticks to: the one in the sights, or else the closest one around
int DeathmatchWorld::PickPotato(const DmCar& car) const {
    auto fits = [&](const DmCar& o) { return o.id != car.id && o.alive && o.invulnTimer <= 0.0f && o.potatoTimer <= 0.0f && Vector3Distance(o.pos, car.pos) < kDM.potatoRange; };
    if (car.aimbotHasTarget && car.aimbotTargetId >= 0 && car.aimbotTargetId < static_cast<int>(cars_.size()) && fits(cars_[static_cast<size_t>(car.aimbotTargetId)])) return car.aimbotTargetId;
    int   best  = -1;
    float bestD = kDM.potatoRange;
    for (const auto& o : cars_) if (const float d = Vector3Distance(o.pos, car.pos); fits(o) && o.ghostTimer <= 0.0f && d < bestD) { bestD = d; best = o.id; }
    return best;
}

// Every machine: the bomb of ownerId is now on this car. from = who had it, -1 = just thrown
void DeathmatchWorld::GivePotato(DmCar& to, int ownerId, int from, float secondsLeft) {
    if (from >= 0 && from < static_cast<int>(cars_.size())) cars_[static_cast<size_t>(from)].potatoTimer = 0.0f;
    const Vector3 start = cars_[static_cast<size_t>(from >= 0 && from < static_cast<int>(cars_.size()) ? from : std::clamp(ownerId, 0, static_cast<int>(cars_.size()) - 1))].pos;
    to.potatoTimer = std::clamp(secondsLeft, 0.05f, kDM.potatoSec);
    to.potatoBy    = ownerId;
    to.potatoRest  = kDM.potatoRestSec;
    for (int k = 0; k < 14; ++k) { // Flies from one roof to the other
        const Vector3 p = Vector3Lerp(start, to.pos, static_cast<float>(k) / 13.0f);
        AddParticle(ParticleKind::Glow, { p.x, p.y + 2.2f + 2.5f * std::sin(PI * static_cast<float>(k) / 13.0f), p.z }, { 0, 0, 0 }, DmWeaponTint(DmWeaponKind::HotPotato), 0.7f, 0.25f + 0.02f * static_cast<float>(k), 0.2f);
    }
    if (attractMode_) return;
    const bool mine = to.id == localPlayerIdx_;
    if (mine || from == localPlayerIdx_ || (from < 0 && ownerId == localPlayerIdx_)) audioEvents_.potatoStick = true;
    if (!mine && (from == localPlayerIdx_ || (from < 0 && ownerId == localPlayerIdx_))) PushAnnouncer(from < 0 ? "PATATE CHAUDE !" : "BOMBE REFILEE !", "SUR " + to.driverName, DmWeaponTint(DmWeaponKind::HotPotato), 1.6f);
}

void DeathmatchWorld::TellPotato(const DmCar& on, int ownerId, int from, float secondsLeft) {
    if (!isMultiplayer_ || !isHost_) return;
    NetDmEventPacket ev{};
    ev.kind     = static_cast<uint8_t>(DmNetEventKind::PotatoMoved);
    ev.actorId  = ownerId >= 0 ? static_cast<uint8_t>(ownerId) : 255;
    ev.victimId = static_cast<uint8_t>(on.id);
    ev.assistId = from >= 0 ? static_cast<uint8_t>(from) : 255;
    ev.targetId = static_cast<int32_t>(std::lround(secondsLeft * 1000.0f)); // 0 = it blows up
    ev.px = on.pos.x; ev.py = on.pos.y; ev.pz = on.pos.z;
    outgoingEvents_.push_back(ev);
}

// Host or solo, for two cars that touch each other
void DeathmatchWorld::PassPotato(DmCar& a, DmCar& b) {
    DmCar& from = a.potatoTimer > 0.0f ? a : b;
    DmCar& to   = a.potatoTimer > 0.0f ? b : a;
    if (from.potatoTimer <= 0.0f || to.potatoTimer > 0.0f || from.potatoRest > 0.0f || to.invulnTimer > 0.0f) return;
    const float left = std::max(from.potatoTimer, kDM.potatoMinLeft); // Never handed over at the very last moment
    const int   by   = from.potatoBy;
    GivePotato(to, by, from.id, left);
    TellPotato(to, by, from.id, left);
}

void DeathmatchWorld::PotatoBlastFx(DmCar& car) {
    car.potatoTimer = 0.0f;
    AddExplosionFx({ car.pos.x, car.pos.y + 1.0f, car.pos.z }, 13.0f, DmWeaponTint(DmWeaponKind::HotPotato), 14);
    AddShakeFrom(car.pos, 0.9f);
    audioEvents_.explosion = true;
}

void DeathmatchWorld::UpdatePotatoes(CityArena& arena, float dt) {
    for (size_t i = 0; i < cars_.size(); ++i) {
        DmCar& c = cars_[i];
        c.potatoRest = std::max(0.0f, c.potatoRest - dt);
        if (c.potatoTimer <= 0.0f) continue;
        if (!c.alive) { c.potatoTimer = 0.0f; continue; } // Goes with the wreck
        const float was = c.potatoTimer;
        c.potatoTimer -= dt;
        if (c.id == localPlayerIdx_ && std::floor(was * (was < 3.0f ? 4.0f : 2.0f)) != std::floor(c.potatoTimer * (was < 3.0f ? 4.0f : 2.0f))) audioEvents_.potatoTick = true;
        if (c.potatoTimer > 0.0f) continue;
        if (!IsAuthority()) { c.potatoTimer = 0.02f; continue; } // The host decides
        const int     by = c.potatoBy, id = c.id;
        const Vector3 at = c.pos;
        TellPotato(c, by, -1, 0.0f);
        PotatoBlastFx(c);
        ApplyDamageToCar(c, kDM.potatoDmg, by, DmWeaponKind::HotPotato, arena, { 0.0f, 1.0f, 0.0f });
        ApplySplashDamage(at, kDM.potatoSplashRadius, kDM.potatoSplashDmg, kDM.potatoBldgDmg, by, DmWeaponKind::HotPotato, arena, false, id);
        if (matchOver_) return;
    }
}

// ============================================================================
// Black hole: pulls the cars, then blows up
// ============================================================================

// On the car in the sights, or straight ahead before the first wall
Vector3 DeathmatchWorld::VortexSpot(const DmCar& car, const CityArena& arena) const {
    const Vector3 f = car.GetForward(), eye{ car.pos.x, car.pos.y + 1.5f, car.pos.z };
    float reach = kDM.vortexThrow;
    Vector3 dir = f;
    if (car.aimbotHasTarget) {
        const Vector3 to = Vector3Subtract(car.aimbotTargetPos, eye);
        reach = std::clamp(std::hypot(to.x, to.z), kDM.vortexMinThrow, kDM.vortexMaxThrow);
        dir   = FlatDir(to.x, to.z, f);
    }
    const float slope = std::tan(std::clamp(car.pitch, -0.35f, 0.35f));
    float hd = 0.0f; int hb = -1;
    if (arena.RaycastLOS(eye, { eye.x + dir.x * reach, eye.y + slope * reach + 0.5f, eye.z + dir.z * reach }, hd, hb)) reach = std::max(6.0f, hd - 4.0f);
    Vector3 p{ car.pos.x + dir.x * reach, car.pos.y + slope * reach + 1.0f, car.pos.z + dir.z * reach };
    p.y = arena.GroundHeightAt(p);
    return p;
}

// Every machine
void DeathmatchWorld::OpenVortex(int ownerId, Vector3 at) {
    if (vortices_.size() >= 4) vortices_.erase(vortices_.begin());
    vortices_.push_back({ at, ownerId, kDM.vortexSec });
    AddEmpFx({ at.x, at.y + 1.0f, at.z }, 9.0f, DmWeaponTint(DmWeaponKind::BlackHole));
    if (Vector3Distance(GetPlayer().pos, at) < 160.0f) audioEvents_.vortexOpen = true;
    if (!isMultiplayer_ || !isHost_) return;
    NetDmEventPacket ev{};
    ev.kind    = static_cast<uint8_t>(DmNetEventKind::VortexOpened);
    ev.actorId = ownerId >= 0 ? static_cast<uint8_t>(ownerId) : 255;
    ev.px = at.x; ev.py = at.y; ev.pz = at.z;
    outgoingEvents_.push_back(ev);
}

void DeathmatchWorld::UpdateVortices(CityArena& arena, float dt) {
    for (size_t i = 0; i < vortices_.size(); ++i) {
        DmVortex& v = vortices_[i];
        v.left -= dt;
        for (auto& c : cars_) { // Each machine pulls the cars it drives. The one who threw it is spared
            if (c.isRemoteHuman || !c.alive || c.id == v.ownerId || c.invulnTimer > 0.0f || std::fabs(c.pos.y - v.pos.y) > 5.0f) continue;
            const float dx = v.pos.x - c.pos.x, dz = v.pos.z - c.pos.z, d = std::hypot(dx, dz);
            if (d > kDM.vortexRadius || d < 0.5f) continue;
            const float near01 = 1.0f - d / kDM.vortexRadius, pull = kDM.vortexPullFar + (kDM.vortexPullNear - kDM.vortexPullFar) * near01;
            const Vector3 n{ dx / d, 0.0f, dz / d }, side{ n.z, 0.0f, -n.x };
            c.impulse.x += (n.x + 0.25f * side.x) * pull * dt;
            c.impulse.z += (n.z + 0.25f * side.z) * pull * dt;
            c.forwardSpeed *= 1.0f - std::min(1.0f, (0.3f + kDM.vortexDrag * near01) * dt);
        }
        if (particles_.size() < 900 && (tick_ % 3u) == 0u) { // Dust and sparks drawn in
            const float a = RngRange(rngState_, 0.0f, 2.0f * PI), r = RngRange(rngState_, 9.0f, kDM.vortexRadius * 0.9f), sp = r / 0.8f;
            const Vector3 o{ std::cos(a), 0.0f, std::sin(a) }, s{ -o.z, 0.0f, o.x };
            AddParticle((tick_ & 1u) ? ParticleKind::Smoke : ParticleKind::Glow, { v.pos.x + o.x * r, v.pos.y + RngRange(rngState_, 0.4f, 3.0f), v.pos.z + o.z * r }, { -o.x * sp + s.x * 6.0f, 1.5f, -o.z * sp + s.z * 6.0f },
                        (tick_ & 1u) ? Color{ 96, 88, 120, 150 } : DmWeaponTint(DmWeaponKind::BlackHole), RngRange(rngState_, 0.4f, 0.9f), 0.75f, 0.3f);
        }
        if (v.left > 0.0f) continue;
        const Vector3 at{ v.pos.x, v.pos.y + 1.0f, v.pos.z };
        const int     by = v.ownerId;
        AddExplosionFx(at, kDM.vortexBlastRadius, DmWeaponTint(DmWeaponKind::BlackHole), 14);
        AddEmpFx(at, kDM.vortexBlastRadius * 1.3f, DmWeaponTint(DmWeaponKind::BlackHole));
        AddShakeFrom(at, 1.0f);
        audioEvents_.explosion = true;
        ApplySplashDamage(at, kDM.vortexBlastRadius, kDM.vortexDmg, kDM.vortexBldgDmg, by, DmWeaponKind::BlackHole, arena, false);
        if (matchOver_) return;
    }
    vortices_.erase(std::remove_if(vortices_.begin(), vortices_.end(), [](const DmVortex& v) { return v.left <= 0.0f; }), vortices_.end());
}

// ============================================================================
// Ghost: off the maps and out of the sights until its first shot
// ============================================================================

void DeathmatchWorld::StartGhost(DmCar& car) {
    car.ghostTimer = kDM.ghostSec;
    for (auto& pr : projectiles_) if (pr.active && pr.targetCarId == car.id) pr.targetCarId = -1;
    for (auto& c : cars_) if (c.missileLockId == car.id) { c.missileLockId = -1; c.missileLockProg = 0.0f; }
    AddEmpFx(car.pos, 6.0f, DmWeaponTint(DmWeaponKind::Ghost));
    if (car.isPlayer || Vector3Distance(GetPlayer().pos, car.pos) < 80.0f) audioEvents_.ghostOn = true;
    if (car.id == localPlayerIdx_ && !attractMode_) PushAnnouncer("FANTOME", "INVISIBLE JUSQU'A TON PREMIER TIR", DmWeaponTint(DmWeaponKind::Ghost), 1.6f);
}

void DeathmatchWorld::UpdateRareWeapons(CityArena& arena, float dt) {
    if (dt <= 0.0f) return;
    for (auto& c : cars_) if (c.ghostTimer > 0.0f) c.ghostTimer = c.alive ? std::max(0.0f, c.ghostTimer - dt) : 0.0f;
    UpdateStrike(arena, dt);
    if (!matchOver_ || endTime_ > 0.0f) UpdatePotatoes(arena, dt);
    UpdateVortices(arena, dt);
}

} // namespace game
