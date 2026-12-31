#include "deathmatch.h"
#include "city_mesh.h"
#include "raymath.h"
#include <algorithm>
#include <cmath>

// Abilities of the three cars. They all start with the nitro, once their own gauge is full:
// Interceptor = blade (flips the cars it hits), Muscle = harpoon, Juggernaut = bulldozer (through the buildings).
// Online, the host decides who is flipped or hooked and which building falls; every machine then moves its own cars.

namespace game {

bool DeathmatchWorld::AbilityReady(const DmCar& car) const {
    return car.alive && car.abilityCd <= 0.0f && car.empTimer <= 0.0f && car.flipTimer <= 0.0f && !matchOver_ &&
           (!IsBot(car) || car.abilityTell >= kDM.botTellSec);
}

void DeathmatchWorld::StartAbilityCooldown(DmCar& car) const {
    car.abilityCd   = kDM.archetypes[static_cast<int>(car.archetype)].abilityCooldown * (IsBot(car) ? kDM.botAbilityPause : 1.0f);
    car.abilityTell = 0.0f;
}

// ============================================================================
// Interceptor: the blade
// ============================================================================

bool DeathmatchWorld::CanBlade(const DmCar& att, const DmCar& vic) const {
    if (att.archetype != DmArchetype::Interceptor || !att.nitroOn || !AbilityReady(att)) return false;
    if (!vic.alive || vic.ccImmune > 0.0f || vic.invulnTimer > 0.0f || vic.flipTimer > 0.0f || vic.nitroRamTimer > 0.0f) return false;
    const float speed = std::hypot(att.vel.x, att.vel.z), dx = vic.pos.x - att.pos.x, dz = vic.pos.z - att.pos.z, d = std::max(0.01f, std::hypot(dx, dz));
    if (speed < kDM.bladeMinSpeed || att.vel.x * dx + att.vel.z * dz < 0.5f * speed * d) return false;
    const Vector3 a = att.GetForward(), v = vic.GetForward();
    return vic.archetype != DmArchetype::Juggernaut || a.x * v.x + a.z * v.z > -0.45f; // Too heavy to be lifted by the nose
}

void DeathmatchWorld::FlipCar(DmCar& vic, DmCar& att, CityArena& arena) {
    vic.flipTimer    = kDM.flipSec;
    vic.ccImmune     = kDM.flipSec + kDM.abilityImmuneSec;
    vic.airborne     = true;
    vic.verticalVel  = 7.5f;
    vic.forwardSpeed *= 0.55f;
    vic.mortarLeft = 0;
    vic.missileLockProg = 0.0f;
    StartAbilityCooldown(att);
    for (auto& c : cars_) if (c.hookTarget == vic.id) ReleaseHook(c);
    if (vic.hookTarget >= 0) ReleaseHook(vic);
    EmitSparks({ vic.pos.x, vic.pos.y + 0.4f, vic.pos.z }, 34, Color{ 255, 224, 140, 255 });
    AddShakeFrom(vic.pos, 0.55f);
    audioEvents_.ballHit.Add(vic.pos);
    if (att.id == localPlayerIdx_ && !attractMode_)      PushAnnouncer("RETOURNE !", vic.driverName, Color{ 96, 226, 255, 255 }, 1.6f);
    else if (vic.id == localPlayerIdx_ && !attractMode_) PushAnnouncer("SUR LE TOIT !", "RETOURNE PAR " + att.driverName, Color{ 255, 92, 72, 255 }, 1.6f);
    if (!IsAuthority()) return;
    if (isMultiplayer_) {
        NetDmEventPacket ev{};
        ev.kind     = static_cast<uint8_t>(DmNetEventKind::CarFlipped);
        ev.actorId  = static_cast<uint8_t>(att.id);
        ev.victimId = static_cast<uint8_t>(vic.id);
        outgoingEvents_.push_back(ev);
    }
    ApplyDamageToCar(vic, kDM.bladeDmg, att.id, DmWeaponKind::None, arena, att.GetForward(), false, false, true);
}

// ============================================================================
// Muscle: the harpoon
// ============================================================================

int DeathmatchWorld::FindHookTarget(const DmCar& car, const CityArena& arena) const {
    const Vector3 f = car.GetForward(), eye{ car.pos.x, car.pos.y + 1.0f, car.pos.z };
    int best = -1;
    const float cone = IsBot(car) ? kDM.hookBotConeCos : kDM.hookConeCos;
    float bestScore = 1e9f;
    for (const auto& o : cars_) {
        if (o.id == car.id || !o.alive || o.ccImmune > 0.0f || o.invulnTimer > 0.0f || o.hookedBy >= 0 || o.nitroRamTimer > 0.0f) continue;
        const Vector3 to{ o.pos.x - car.pos.x, o.pos.y - car.pos.y, o.pos.z - car.pos.z };
        const float d = std::hypot(to.x, to.z);
        if (d < 2.5f || d > kDM.hookRange || std::fabs(to.y) > 6.0f) continue;
        const float dot = (to.x * f.x + to.z * f.z) / d;
        float hd = 0.0f; int hb = -1;
        const float score = d / kDM.hookRange + 0.7f * (1.0f - dot); // Close and in front first
        if (dot <= cone || score >= bestScore || arena.RaycastLOS(eye, { o.pos.x, o.pos.y + 1.0f, o.pos.z }, hd, hb)) continue;
        bestScore = score;
        best      = o.id;
    }
    return best;
}

void DeathmatchWorld::ShootHook(DmCar& car, const CityArena& arena) {
    if (car.isRemoteHuman || !AbilityReady(car)) return;
    const int id = FindHookTarget(car, arena);
    if (id < 0) return;
    car.hookArm = 0.0f;
    if (IsAuthority()) { AttachHook(car, cars_[static_cast<size_t>(id)]); return; }
    NetDmFirePacket fp{};
    fp.shooterId    = static_cast<uint8_t>(car.id);
    fp.weaponKind   = 8;
    fp.lockedTarget = static_cast<uint8_t>(id);
    fp.px = car.pos.x; fp.py = car.pos.y; fp.pz = car.pos.z;
    const Vector3 f = car.GetForward();
    fp.dx = f.x; fp.dy = f.y; fp.dz = f.z;
    outgoingFires_.push_back(fp);
    car.abilityCd = 1.0f; // The real cooldown starts with the answer of the host
}

void DeathmatchWorld::AttachHook(DmCar& car, DmCar& vic) {
    if (car.hookTarget >= 0) ReleaseHook(car);
    car.hookTarget = vic.id;
    car.hookTimer  = kDM.hookSec;
    car.hookLen    = Vector3Distance(car.pos, vic.pos);
    vic.hookedBy   = car.id;
    StartAbilityCooldown(car);
    EmitSparks({ vic.pos.x, vic.pos.y + 0.9f, vic.pos.z }, 16, Color{ 255, 214, 120, 255 });
    audioEvents_.hookFire.Add(car.pos);
    if (car.id == localPlayerIdx_ && !attractMode_)      PushAnnouncer("HARPONNE !", vic.driverName, Color{ 255, 176, 64, 255 }, 1.4f);
    else if (vic.id == localPlayerIdx_ && !attractMode_) PushAnnouncer("HARPONNE !", "PASSEZ DERRIERE UN IMMEUBLE", Color{ 255, 92, 72, 255 }, 1.8f);
    if (isMultiplayer_ && isHost_) {
        NetDmEventPacket ev{};
        ev.kind     = static_cast<uint8_t>(DmNetEventKind::CarHooked);
        ev.actorId  = static_cast<uint8_t>(car.id);
        ev.victimId = static_cast<uint8_t>(vic.id);
        outgoingEvents_.push_back(ev);
    }
}

void DeathmatchWorld::ReleaseHook(DmCar& car) {
    if (car.hookTarget >= 0 && car.hookTarget < static_cast<int>(cars_.size())) {
        DmCar& v = cars_[static_cast<size_t>(car.hookTarget)];
        v.hookedBy = -1;
        v.ccImmune = std::max(v.ccImmune, kDM.abilityImmuneSec);
    }
    car.hookTarget = -1;
    car.hookTimer  = 0.0f;
}

// ------------------------------------------------------------------ Switch

// Random opponent to exchange places with, or -1. Neither inside a building nor protected after its return
int DeathmatchWorld::PickSwap(const DmCar& car) {
    if (car.bulldozeTimer > 0.0f) return -1;
    int list[16], n = 0;
    for (const auto& o : cars_) if (o.id != car.id && o.alive && o.invulnTimer <= 0.0f && o.bulldozeTimer <= 0.0f && n < 16) list[n++] = o.id;
    return n > 0 ? list[std::min(n - 1, static_cast<int>(Rng01(rngState_) * static_cast<float>(n)))] : -1;
}

void DeathmatchWorld::UpdateSwaps() {
    if (!IsAuthority()) return;
    for (auto& c : cars_) {
        if (!c.swapArm) continue;
        c.swapArm = false;
        const int o = c.alive ? PickSwap(c) : -1;
        if (o >= 0) SwapCars(c, cars_[static_cast<size_t>(o)]);
    }
}

// Each one keeps its car, its health and its weapon: only the places change, with their heading and speed
void DeathmatchWorld::SwapCars(DmCar& car, DmCar& other) {
    const DmCar a = car, b = other;
    PresentSwap(car, other);
    PlaceSwapped(car, b.pos, b.yaw, b.forwardSpeed);
    PlaceSwapped(other, a.pos, a.yaw, a.forwardSpeed);
    if (!isMultiplayer_) return;
    for (int k = 0; k < 2; ++k) {
        const DmCar& to = k ? a : b;
        NetDmEventPacket ev{};
        ev.kind     = static_cast<uint8_t>(DmNetEventKind::CarsSwapped);
        ev.actorId  = static_cast<uint8_t>(a.id);
        ev.victimId = static_cast<uint8_t>(b.id);
        ev.flags    = static_cast<uint8_t>(k);
        ev.targetId = static_cast<int32_t>(std::lround(to.yaw * 1000.0f));
        ev.points   = static_cast<int16_t>(std::lround(std::clamp(to.forwardSpeed, -300.0f, 300.0f) * 100.0f));
        ev.px = to.pos.x; ev.py = to.pos.y; ev.pz = to.pos.z;
        outgoingEvents_.push_back(ev);
    }
}

void DeathmatchWorld::PlaceSwapped(DmCar& car, Vector3 pos, float yaw, float speed) {
    if (!std::isfinite(yaw) || !std::isfinite(speed)) return;
    ResetCarAt(car, pos, yaw);
    car.groundY        = FloorUnder(pos);
    car.airborne       = pos.y > car.groundY + 0.6f;
    car.forwardSpeed   = std::clamp(speed, -20.0f, 90.0f);
    car.vel            = Vector3Scale(car.GetForward(), car.forwardSpeed);
    car.flipTimer      = 0.0f;
    car.slamBy         = -1;
    car.netIgnoreTimer = 1.0f; // Drop the packets still describing the former place
    car.netHasTarget   = false;
    AddEmpFx(pos, 7.0f, DmWeaponTint(DmWeaponKind::Switch));
    EmitSparks({ pos.x, pos.y + 1.0f, pos.z }, 26, Color{ 206, 150, 255, 255 });
}

// Everything but the places, on every machine
void DeathmatchWorld::PresentSwap(DmCar& car, DmCar& other) {
    for (auto& c : cars_) {
        if (c.hookTarget >= 0 && (c.id == car.id || c.id == other.id || c.hookTarget == car.id || c.hookTarget == other.id)) ReleaseHook(c);
    }
    // The missiles and shells on their way to the first car now have the second one in front of them. Those that chased the second one have lost it
    for (auto& pr : projectiles_) {
        if (!pr.active || pr.frozen || (pr.kind != DmWeaponKind::HomingMissiles && pr.kind != DmWeaponKind::SuperOrbital)) continue;
        if (pr.targetCarId == car.id) {
            pr.targetCarId = other.id;
            if (pr.ownerId == other.id) pr.ownerId = car.id;
        } else if (pr.targetCarId == other.id) pr.targetCarId = -1;
    }
    car.missileWarning = other.missileWarning = false;
    car.missileEta     = other.missileEta     = 99.0f;
    car.missileLockId  = other.missileLockId  = -1;
    car.missileLockProg = other.missileLockProg = 0.0f;
    other.swapBy    = car.id;
    other.swapTimer = kDM.switchKillSec;
    audioEvents_.swap.Add(car.pos);
    audioEvents_.swap.Add(other.pos);
    if (attractMode_) return;
    if (car.id == localPlayerIdx_)        PushAnnouncer("SWITCH !", "VOUS ETES A LA PLACE DE " + other.driverName, DmWeaponTint(DmWeaponKind::Switch), 1.6f);
    else if (other.id == localPlayerIdx_) PushAnnouncer("SWITCH !", car.driverName + " A PRIS VOTRE PLACE", Color{ 255, 92, 72, 255 }, 1.8f);
}

void DeathmatchWorld::UpdateHooks(CityArena& arena, float dt) {
    for (auto& c : cars_) {
        if (c.hookTarget < 0) continue;
        DmCar& v = cars_[static_cast<size_t>(c.hookTarget)];
        c.hookTimer -= dt;
        const Vector3 a{ c.pos.x, c.pos.y + 1.0f, c.pos.z }, b{ v.pos.x, v.pos.y + 1.0f, v.pos.z };
        const float dist = Vector3Distance(a, b);
        float hd = 0.0f; int hb = -1;
        const bool cut = arena.RaycastLOS(a, b, hd, hb);
        if (cut) EmitSparks(Vector3Lerp(a, b, std::clamp(hd / std::max(1.0f, dist), 0.0f, 1.0f)), 18, Color{ 255, 230, 160, 255 });
        if (cut || c.hookTimer <= 0.0f || !c.alive || !v.alive || c.empTimer > 0.0f || dist > kDM.hookRange * kDM.hookBreakMult) { ReleaseHook(c); continue; }
        c.hookLen = std::max(kDM.hookMinLen, c.hookLen - kDM.hookReelPerSec * dt);
        const float stretch = dist - c.hookLen;
        if (v.isRemoteHuman && IsAuthority() && v.hitCooldown <= 0.0f) { // Its own machine moves it: the host only looks at the walls
            const CityArenaSample s = arena.SampleGroundAndWalls(v.pos, kDM.carRadius + 0.5f, v.pos.y);
            const float l = std::hypot(s.wallPush.x, s.wallPush.z);
            const float into = l > 0.001f ? -(v.vel.x * s.wallPush.x + v.vel.z * s.wallPush.z) / l : 0.0f;
            if (s.hitWall && into > kDM.hookWallMinSpeed) {
                v.hitCooldown = 0.45f;
                ApplyDamageToCar(v, 8.0f + (into - kDM.hookWallMinSpeed) * kDM.hookWallDmg, c.id, DmWeaponKind::None, arena, Vector3Negate(v.GetForward()), false, false, true);
                if (!v.alive) { ReleaseHook(c); continue; }
            }
        }
        if (stretch <= 0.0f) continue;
        const Vector3 n{ (a.x - b.x) / dist, 0.0f, (a.z - b.z) / dist };
        if (!v.isRemoteHuman) { // Each machine pulls the cars it drives
            const float pull = std::min(105.0f, 24.0f + 10.0f * stretch) / std::sqrt(kDM.archetypes[static_cast<int>(v.archetype)].mass);
            v.impulse.x += n.x * pull * dt; v.impulse.z += n.z * pull * dt;
            v.forwardSpeed *= 1.0f - std::min(1.0f, 1.1f * dt);
        }
        if (!c.isRemoteHuman) c.forwardSpeed *= 1.0f - std::min(1.0f, 0.30f * dt);
    }
}

// ============================================================================
// Juggernaut: the bulldozer
// ============================================================================

// Called before the walls are tested: a building that gives way is no longer a wall
void DeathmatchWorld::Bulldoze(DmCar& car, CityArena& arena) {
    if (car.archetype != DmArchetype::Juggernaut || car.isRemoteHuman) return;
    const bool running = car.bulldozeTimer > 0.0f;
    if (!running && !(car.nitroOn && AbilityReady(car) && car.forwardSpeed > kDM.bulldozeMinSpeed)) return;
    const int idx = arena.BuildingAt(car.pos, kDM.carRadius + 0.7f, kDM.buildingTallThreshH);
    if (idx < 0) return;
    if (!running) {
        StartAbilityCooldown(car);
        car.bulldozeTimer = kDM.bulldozeSec;
        if (car.isPlayer && !attractMode_) PushAnnouncer("BULLDOZER !", "", Color{ 255, 150, 50, 255 }, 1.2f);
    }
    if (arena.GetBuildings()[static_cast<size_t>(idx)].state == CityBuildingState::Intact) {
        car.forwardSpeed *= 0.93f;
        BreachBuilding(car, idx, arena);
    }
    car.bulldozeTimer = std::max(car.bulldozeTimer, 0.35f); // Never closed in
    if (particles_.size() < 900 && (tick_ & 1u) == 0u) {
        AddParticle(ParticleKind::Smoke, { car.pos.x + RngRange(rngState_, -1.5f, 1.5f), car.pos.y + 1.0f, car.pos.z + RngRange(rngState_, -1.5f, 1.5f) },
                    { RngRange(rngState_, -3.0f, 3.0f), RngRange(rngState_, 1.0f, 4.0f), RngRange(rngState_, -3.0f, 3.0f) }, Color{ 150, 144, 136, 190 }, 1.1f, 1.2f, 2.2f);
    }
}

void DeathmatchWorld::BreachBuilding(DmCar& car, int buildingIdx, CityArena& arena) {
    CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(buildingIdx)];
    const Vector3 f = car.GetForward();
    for (int i = 0; i < 26 && debris_.size() < 200; ++i) { // The wall bursts
        DmDebrisBlock db{};
        db.pos     = { car.pos.x + f.x * 2.2f + RngRange(rngState_, -2.2f, 2.2f), car.pos.y + RngRange(rngState_, 0.3f, 4.0f), car.pos.z + f.z * 2.2f + RngRange(rngState_, -2.2f, 2.2f) };
        db.vel     = { f.x * RngRange(rngState_, 4.0f, 26.0f) + RngRange(rngState_, -7.0f, 7.0f), RngRange(rngState_, 2.0f, 12.0f), f.z * RngRange(rngState_, 4.0f, 26.0f) + RngRange(rngState_, -7.0f, 7.0f) };
        db.angVel  = { RngRange(rngState_, -7.0f, 7.0f), RngRange(rngState_, -7.0f, 7.0f), RngRange(rngState_, -7.0f, 7.0f) };
        db.size    = RngRange(rngState_, 0.25f, 1.1f);
        db.color   = (i & 1) ? Color{ 142, 134, 124, 255 } : Color{ 108, 104, 100, 255 };
        db.life    = RngRange(rngState_, 1.6f, 3.4f);
        db.groundY = car.groundY;
        debris_.push_back(db);
    }
    AddExplosionFx({ car.pos.x + f.x * 2.0f, car.pos.y + 1.4f, car.pos.z + f.z * 2.0f }, 6.0f, Color{ 206, 190, 168, 255 }, 0);
    AddShakeFrom(car.pos, 0.8f);
    audioEvents_.chainExplosion.Add(car.pos);
    if (car.id < 32) b.crushedMask |= (1u << car.id);
    if (!IsAuthority() && !car.isRemoteHuman) {
        NetDmFirePacket fp{};
        fp.shooterId    = static_cast<uint8_t>(car.id);
        fp.weaponKind   = 9;
        fp.lockedTarget = static_cast<uint8_t>(buildingIdx & 0xFF);
        fp.flags        = static_cast<uint8_t>(buildingIdx >> 8);
        fp.px = car.pos.x; fp.py = car.pos.y; fp.pz = car.pos.z;
        fp.dx = f.x; fp.dy = f.y; fp.dz = f.z;
        outgoingFires_.push_back(fp);
    }
    arena.StartCollapse(buildingIdx, car.id, { -f.x, -f.z }, 0); // Falls behind the car
}

// The player on a straight street, a target or a building in front
void DeathmatchWorld::StageForTest(int demo, const CityArena& arena) {
    if (demo >= 18) { // What the player is warned of, or shown
        if (demo < 20) attractMode_ = false;
        DmCar& me = GetPlayerMutable();
        me.invulnTimer = 0.0f;
        const Vector3 f = me.GetForward();
        const Vector3 behind{ me.pos.x - f.x * 60.0f + f.z * 22.0f, me.pos.y + 1.6f, me.pos.z - f.z * 60.0f - f.x * 22.0f };
        if (demo == 18) {
            DmProjectile p{};
            p.active = true; p.kind = DmWeaponKind::HomingMissiles; p.ownerId = me.id == 0 ? 1 : 0; p.targetCarId = me.id;
            p.pos = behind;
            const Vector3 d = Vector3Normalize(Vector3Subtract(me.pos, behind));
            p.vel = Vector3Scale(d, kDM.missileSpeed);
            p.life = 5.0f;
            projectiles_.push_back(p);
        } else if (demo == 19) {
            DmCar& o = cars_[me.id == 0 ? 1 : 0];
            o.alive = true; o.pos = { behind.x, me.pos.y, behind.z };
            o.secondaryWeapon = DmWeaponKind::HomingMissiles; o.secondaryAmmo = 4; o.missileLockId = me.id;
            o.missileLockProg = matchTime_ > 0.0f && std::fmod(matchTime_, 2.0f) < 1.0f ? 0.6f : 1.0f;
        } else if (demo == 20) { ++playerPedHits_; playerPedHitPower_ = 0.8f; }
        else if (demo == 21) FinishMatch();
        else if (demo == 27) { attractMode_ = false; GiveWeaponForTest(DmWeaponKind::Switch, 1); for (auto& c : cars_) c.invulnTimer = 0.0f; me.swapArm = true; }
        else if (demo >= 28) { // 28 = orbital strike, 29 = hot potato, 30 = black hole, 31 = ghost
            attractMode_ = false;
            for (auto& c : cars_) c.invulnTimer = 0.0f;
            if (demo == 33 || demo == 34) for (float far : { 25.0f, 60.0f, 100.0f, 140.0f }) { DmMine k{}; k.id = 900 + static_cast<int>(far); k.ownerId = me.id == 0 ? 1 : 0; k.pos = demo == 34 ? arena.ToWorld(444.0f + far * 0.06f, -150.0f + far, 0.1f) : Vector3{ me.pos.x + f.x * far + f.z * 2.0f, me.pos.y + 0.1f, me.pos.z + f.z * far - f.x * 2.0f }; mines_.push_back(k); }
            else if (demo == 28) StartStrike(1, arena);
            else if (demo == 29) GivePotato(me, 1, -1, 5.3f);
            else if (demo == 30) {
                const Vector3 at{ me.pos.x + f.x * 40.0f, me.pos.y, me.pos.z + f.z * 40.0f };
                int k = 0;
                for (auto& c : cars_) if (!c.isPlayer && k < 4) { const float a = 1.6f * static_cast<float>(k++); ResetCarAt(c, { at.x + std::cos(a) * 15.0f, me.pos.y, at.z + std::sin(a) * 6.0f }, a); c.alive = true; }
                OpenVortex(me.id, { at.x, arena.TerrainY(at.x, at.z), at.z });
            }
            else if (demo == 35) { for (auto& c : cars_) if (!c.isPlayer) c.empTimer = 30.0f; StartMortar(me); }
            else StartGhost(me);
        }
        else if (demo == 26) { // Opponents down the street, from close to far, the second one most wanted
            static const float at[6][2] = { { 9.0f, -4.5f }, { 16.0f, 4.0f }, { 45.0f, -2.0f }, { 75.0f, 5.0f }, { 120.0f, -4.0f }, { 180.0f, 2.0f } };
            int k = 0;
            for (auto& c : cars_) {
                if (c.isPlayer || k >= 6) continue;
                ResetCarAt(c, { me.pos.x + f.x * at[k][0] + f.z * at[k][1], me.pos.y, me.pos.z + f.z * at[k][0] - f.x * at[k][1] }, me.yaw + 0.5f * static_cast<float>(k));
                c.alive = true; c.hp = c.maxHp * (1.0f - 0.12f * static_cast<float>(k)); c.mostWanted = k == 1;
                if (k == 1) { mostWantedId_ = c.id; c.killStreak = kDM.mostWantedMinStreak; }
                ++k;
            }
        }
        return;
    }
    attractMode_ = false; // The imposed controls drive the car
    GetPlayerMutable().aiWall = -1;
    if (demo >= 10) for (auto& c : cars_) if (!c.isPlayer) { c.alive = false; c.respawnTimer = 60.0f; }
    if (demo < 8 || cars_.size() < 2) return;
    DmCar& me = GetPlayerMutable();
    DmCar& o  = cars_[me.id == 0 ? 1 : 0];
    if (demo <= 9) {
        const Vector3 f = me.GetForward();
        const float gap = demo == 8 ? 26.0f : 24.0f;
        ResetCarAt(o, { me.pos.x + f.x * gap, me.pos.y, me.pos.z + f.z * gap }, me.yaw);
        o.invulnTimer = 0.0f;
        me.forwardSpeed = o.forwardSpeed = demo == 8 ? 40.0f : 20.0f;
        if (demo == 8) o.forwardSpeed = 4.0f;
    } else {
        for (const auto& b : arena.GetBuildings()) {
            if (b.height < 18.0f || b.height >= kDM.buildingTallThreshH || b.state != CityBuildingState::Intact) continue;
            Vector3 from{}, to = b.PointToWorld(0.0f, 0.0f, 0.0f);
            bool ok = false;
            for (int k = 0; k < 4 && !ok; ++k) {
                const float s = (k & 1) ? 1.0f : -1.0f, gap = 20.0f;
                from = k < 2 ? b.PointToWorld(0.0f, 0.0f, s * (b.halfD + gap)) : b.PointToWorld(s * (b.halfW + gap), 0.0f, 0.0f);
                from.y = arena.TerrainY(from.x, from.z);
                float hd = 0.0f; int hb = -1;
                ok = arena.RaycastLOS({ from.x, from.y + 1.5f, from.z }, { to.x, to.y + 1.5f, to.z }, hd, hb) && hb == b.id && !arena.SampleGroundAndWalls(from, 3.0f, from.y).hitWall;
            }
            if (!ok) continue;
            ResetCarAt(me, from, std::atan2(to.x - from.x, to.z - from.z));
            if (demo == 10) me.forwardSpeed = 34.0f;
            break;
        }
    }
    me.nitro = 1.0f;
    me.invulnTimer = 0.0f;
}

// ============================================================================
// Bots
// ============================================================================

bool DeathmatchWorld::BotWantsAbility(DmCar& car, const CityArena& arena, float dist, float diff) const {
    if (car.abilityCd > 0.0f || car.nitro < 0.22f || car.empTimer > 0.0f) return false;
    switch (car.archetype) {
        case DmArchetype::Interceptor: {
            if (car.aimbotTargetId < 0 || !car.aiMayShoot) return false;
            const DmCar& t = cars_[static_cast<size_t>(car.aimbotTargetId)];
            const float d = Vector3Distance(t.pos, car.pos);
            return d > 10.0f && d < 60.0f && car.forwardSpeed > 26.0f && t.ccImmune <= 0.0f && std::fabs(car.turretYaw) < 0.16f;
        }
        case DmArchetype::ArmoredMuscle: return car.aiMayShoot && FindHookTarget(car, arena) >= 0;
        case DmArchetype::Juggernaut:    return car.aiBreach && dist < 70.0f && std::fabs(diff) < 0.2f && car.forwardSpeed > 12.0f;
    }
    return false;
}

} // namespace game
