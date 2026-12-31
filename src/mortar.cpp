// Orbital mortar: six shells fired one after the other. Each climbs above the roofs, picks its own car, dives on it,
// and stops following it a moment before the impact. The host picks and aims; the others are told, and draw the same flight
#include "deathmatch.h"
#include "city_mesh.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

constexpr int kPhasePicked = 0, kPhaseAimed = 1; // assistId of the network event

float FlightSec() { return kDM.mortarRiseSec + kDM.mortarFollowSec + kDM.mortarFrozenSec; }

Vector3 SafeDir(Vector3 v, Vector3 fallback) { return Vector3LengthSqr(v) > 1e-6f ? Vector3Normalize(v) : fallback; }

} // namespace

// Cars a shell may chase: neither hidden, nor just back in the match, nor in a tunnel
bool DeathmatchWorld::MortarSees(const DmCar& target, int ownerId, Vector3 from, const CityArena& arena) const {
    return target.id != ownerId && target.alive && target.invulnTimer <= 0.0f && target.ghostTimer <= 0.0f && arena.RelativeY(target.pos) > -3.0f
        && std::hypot(target.pos.x - from.x, target.pos.z - from.z) <= kDM.mortarRange;
}

// The closest one, but a car that already has a shell comes after all those that have none, and one behind a tower after all the others
int DeathmatchWorld::PickMortar(int ownerId, Vector3 from, const CityArena& arena) const {
    int best = -1, bestShells = 0;
    float bestD = 0.0f;
    const Vector3 high{ from.x, from.y + kDM.mortarHeight, from.z };
    for (const auto& c : cars_) {
        if (!MortarSees(c, ownerId, from, arena)) continue;
        int shells = 0;
        for (const auto& pr : projectiles_) if (pr.active && pr.kind == DmWeaponKind::SuperOrbital && pr.ownerId == ownerId && pr.targetCarId == c.id) ++shells;
        const float d = std::hypot(c.pos.x - from.x, c.pos.z - from.z);
        float hd = 0.0f; int hb = -1;
        if (arena.RaycastLOS(high, { c.pos.x, high.y - 0.25f * kDM.mortarHeight, c.pos.z }, hd, hb)) shells += 100;
        if (best >= 0 && (shells > bestShells || (shells == bestShells && d >= bestD))) continue;
        best = c.id; bestShells = shells; bestD = d;
    }
    return best;
}

// Where the car will be at the impact if it keeps going: braking hard or turning is a way out
Vector3 DeathmatchWorld::MortarAim(const DmCar& car, const CityArena& arena) const {
    const Vector3 eye{ car.pos.x, car.pos.y + 1.2f, car.pos.z };
    Vector3 to{ eye.x + car.vel.x * kDM.mortarFrozenSec, eye.y, eye.z + car.vel.z * kDM.mortarFrozenSec };
    float hd = 0.0f; int hb = -1;
    if (arena.RelativeY(car.pos) < -3.0f) return { to.x, arena.TerrainY(to.x, to.z), to.z }; // The ground above the tunnel
    if (const Vector3 way = Vector3Subtract(to, eye); arena.RaycastLOS(eye, to, hd, hb) && hb >= 0) to = Vector3Add(eye, Vector3Scale(Vector3Normalize(way), std::max(0.0f, hd - 1.5f)));
    to.y = arena.GroundHeightAt({ to.x, car.pos.y + 1.0f, to.z });
    return to;
}

// Beside a car that dropped flares: behind it, or on the side where no building stands
Vector3 DeathmatchWorld::MortarMiss(const DmCar& car, const CityArena& arena) const {
    const Vector3 f = car.GetForward(), r = car.GetRight();
    Vector3 to = car.pos;
    for (const Vector3 d : { Vector3{ -f.x, 0, -f.z }, r, Vector3{ -r.x, 0, -r.z }, f }) {
        to = { car.pos.x + d.x * kDM.mortarMissBy, car.pos.y, car.pos.z + d.z * kDM.mortarMissBy };
        if (arena.InsideArena(to, 2.0f) && arena.BuildingAt({ to.x, to.y + 1.0f, to.z }, 1.0f, 1e9f) < 0) break;
    }
    to.y = arena.RelativeY(car.pos) < -3.0f ? arena.TerrainY(to.x, to.z) : arena.GroundHeightAt({ to.x, car.pos.y + 1.0f, to.z });
    return to;
}

void DeathmatchWorld::TellMortar(const DmProjectile& sh, int phase) {
    if (!isMultiplayer_ || !isHost_) return;
    NetDmEventPacket ev{};
    ev.kind     = static_cast<uint8_t>(DmNetEventKind::MortarShell);
    ev.actorId  = static_cast<uint8_t>(sh.ownerId);
    ev.victimId = sh.targetCarId >= 0 ? static_cast<uint8_t>(sh.targetCarId) : 255;
    ev.assistId = static_cast<uint8_t>(phase);
    ev.targetId = sh.shell;
    ev.px = sh.goal.x; ev.py = sh.goal.y; ev.pz = sh.goal.z;
    outgoingEvents_.push_back(ev);
}

// Every machine: the alarm, then the six shells
void DeathmatchWorld::StartMortar(DmCar& car) {
    car.mortarLeft  = kDM.mortarShells;
    car.mortarTimer = 0.0f;
    audioEvents_.strikeAlarm = true;
    if (attractMode_) return;
    const bool mine = car.id == localPlayerIdx_;
    PushAnnouncer("MORTIER ORBITAL !", mine ? "SIX OBUS CHERCHENT LEUR CIBLE" : "PAR " + car.driverName, Color{ 255, 196, 52, 255 }, 2.4f);
}

DmProjectile& DeathmatchWorld::AddShell(DmCar& car, int index) {
    const Vector3 f = car.GetForward();
    DmProjectile p{};
    p.id      = nextProjId_++;
    p.kind    = DmWeaponKind::SuperOrbital;
    p.ownerId = car.id;
    p.shell   = index;
    p.life    = FlightSec() + 2.0f;
    p.pos     = p.from = { car.pos.x, car.pos.y + 2.2f, car.pos.z };
    p.goal    = p.aim  = { p.pos.x + f.x * 60.0f, car.pos.y, p.pos.z + f.z * 60.0f };
    p.lean    = { f.x * kDM.mortarLean + car.vel.x * 0.35f, 0.0f, f.z * kDM.mortarLean + car.vel.z * 0.35f };
    p.vel     = { p.lean.x / kDM.mortarRiseSec, 2.0f * kDM.mortarHeight / kDM.mortarRiseSec, p.lean.z / kDM.mortarRiseSec };
    projectiles_.push_back(p);
    return projectiles_.back();
}

void DeathmatchWorld::UpdateMortar(DmCar& car, float dt) {
    if (car.mortarLeft <= 0) return;
    car.mortarTimer -= dt;
    if (car.mortarTimer > 0.0f) return;
    car.mortarTimer += kDM.mortarInterval;
    const int index = kDM.mortarShells - car.mortarLeft--;
    for (const auto& pr : projectiles_) if (pr.active && pr.shell == index && pr.ownerId == car.id) return; // The host was faster
    LaunchFx(car, AddShell(car, index), index);
    audioEvents_.rocketFire.Add(car.pos);
}

// One step of one shell. The flight is a curve followed by the clock: same place at the same moment on every machine
void DeathmatchWorld::UpdateShell(DmProjectile& sh, CityArena& arena, float dt) {
    const float rise = kDM.mortarRiseSec, dive = kDM.mortarFollowSec + kDM.mortarFrozenSec, before = sh.clock;
    sh.clock += dt;
    const Vector3 apex{ sh.from.x + sh.lean.x, sh.from.y + kDM.mortarHeight, sh.from.z + sh.lean.z };
    const DmCar* target = sh.targetCarId >= 0 && sh.targetCarId < static_cast<int>(cars_.size()) ? &cars_[static_cast<size_t>(sh.targetCarId)] : nullptr;

    if (IsAuthority()) {
        if (before < rise && sh.clock >= rise) { // Looks around from up there
            sh.targetCarId = PickMortar(sh.ownerId, sh.from, arena);
            sh.picked = true;
            target = sh.targetCarId >= 0 ? &cars_[static_cast<size_t>(sh.targetCarId)] : nullptr;
            if (target) sh.goal = MortarAim(*target, arena);
            else sh.goal.y = arena.TerrainY(sh.goal.x, sh.goal.z);
            sh.aim = sh.goal;
            TellMortar(sh, kPhasePicked);
        }
        if (sh.picked && !sh.frozen && sh.clock >= rise + kDM.mortarFollowSec) {
            if (target && target->alive && target->ghostTimer <= 0.0f) sh.goal = MortarAim(*target, arena);
            else sh.targetCarId = -1;
            sh.frozen = true;
            TellMortar(sh, kPhaseAimed);
        }
    } else if (!sh.picked) sh.clock = std::min(sh.clock, rise + (sh.age > rise + 0.8f ? dive : 0.0f)); // Waits up there for the word of the host
    if (sh.picked && !sh.frozen && target && target->alive && target->ghostTimer <= 0.0f) sh.goal = MortarAim(*target, arena);

    const Vector3 off = Vector3Subtract(sh.goal, sh.aim);
    const float   gap = Vector3Length(off), step = kDM.mortarTurn * dt;
    sh.aim = gap <= step ? sh.goal : Vector3Add(sh.aim, Vector3Scale(off, step / gap));

    Vector3 next{};
    if (sh.clock < rise) {
        const float u = sh.clock / rise;
        next = { sh.from.x + sh.lean.x * u, sh.from.y + kDM.mortarHeight * (1.0f - (1.0f - u) * (1.0f - u)), sh.from.z + sh.lean.z * u };
    } else {
        // Crosses the city above the roofs, then comes down almost upright: only the towers are in its way
        const float u = std::min(1.0f, (sh.clock - rise) / dive), w = std::min(1.0f, u / 0.84f), s = w * w * (3.0f - 2.0f * w), fall = std::pow(u, 3.6f);
        next = { apex.x + (sh.aim.x - apex.x) * s, apex.y + (sh.aim.y - apex.y) * fall, apex.z + (sh.aim.z - apex.z) * s };
    }
    float hd = 0.0f; int hb = -1;
    bool  hit = false;
    if (sh.clock >= rise && arena.RaycastLOS(sh.pos, next, hd, hb)) { // A tower on its way
        const Vector3 d = Vector3Normalize(Vector3Subtract(next, sh.pos));
        next = Vector3Add(sh.pos, Vector3Scale(d, std::max(0.0f, hd - 0.05f)));
        hit  = true;
    }
    if (sh.clock >= rise + dive) hit = true;
    if (dt > 0.0f) sh.vel = Vector3Scale(Vector3Subtract(next, sh.pos), 1.0f / dt);
    TrailFx(sh, next, dt);
    sh.pos = next;
    if (!hit) return;
    sh.active = false;
    MortarImpact(DmProjectile(sh), hb, arena); // Copy: the damage may grow the vectors
}

void DeathmatchWorld::MortarImpact(const DmProjectile& sh, int buildingIdx, CityArena& arena) {
    const float   R = kDM.mortarKillRadius, S = kDM.mortarSplashRadius;
    const Vector3 at{ sh.pos.x, sh.pos.y + 0.4f, sh.pos.z };
    ProjectileBlastFx(sh, S);
    if (buildingIdx < 0) {
        if (scorches_.size() >= 28) scorches_.erase(scorches_.begin());
        scorches_.push_back({ { sh.pos.x, sh.pos.y + 0.09f, sh.pos.z }, R, 40.0f, std::floor(RngRange(rngState_, 0.0f, 29.0f)) });
        arena.KnockLightProps(at, R, { 0.0f, 9.0f, 0.0f });
    } else {
        const Vector3 owner = cars_[static_cast<size_t>(sh.ownerId)].pos;
        const CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(buildingIdx)];
        const Vector3 over = SafeDir({ b.center.x - owner.x, 0.0f, b.center.z - owner.z }, { 0, 0, 1 });
        HitFacade(arena, buildingIdx, sh.pos, 2.4f, 6);
        DamageBuilding(arena, buildingIdx, kDM.mortarBldgDmg, sh.ownerId, { over.x, over.z });
    }
    AddShakeFrom(at, 0.95f);
    audioEvents_.strikeHit.Add(at);
    if (IsAuthority()) for (auto& c : cars_) {
        const float dx = c.pos.x - at.x, dz = c.pos.z - at.z, d = std::hypot(dx, dz);
        if (!c.alive || d > S || std::fabs(c.pos.y - sh.pos.y) > 4.5f) continue;
        const Vector3 push = SafeDir({ dx, 0.0f, dz }, { 0, 0, 1 });
        const float   out  = std::clamp((d - R) / (S - R), 0.0f, 1.0f);
        if (c.invulnTimer <= 0.0f) ApplyImpulse(c, Vector3Scale(push, 14.0f - 8.0f * out));
        ApplyDamageToCar(c, d <= R ? kDM.mortarKillDmg : Lerp(kDM.mortarNearDmg, kDM.mortarFarDmg, out), sh.ownerId, DmWeaponKind::SuperOrbital, arena, { 0.0f, -1.0f, 0.0f });
    }
    ApplySplashDamage(at, S, 0.0f, 0.6f * kDM.mortarBldgDmg, sh.ownerId, DmWeaponKind::SuperOrbital, arena, false, -1, buildingIdx);
}

// Flares, on every machine: every shell after this car goes beside it, and never comes back
void DeathmatchWorld::LoseShells(const DmCar& car, const CityArena& arena) {
    bool any = false;
    for (auto& pr : projectiles_) {
        if (!pr.active || pr.kind != DmWeaponKind::SuperOrbital || pr.targetCarId != car.id) continue;
        pr.targetCarId = -1;
        pr.frozen = pr.picked = true;
        pr.goal   = MortarMiss(car, arena);
        TellMortar(pr, kPhaseAimed);
        any = true;
    }
    if (any && car.id == localPlayerIdx_) PushAnnouncer("OBUS LEURRES !", "NE RESTE PAS LA", Color{ 90, 255, 160, 255 }, 1.4f);
}

void DeathmatchWorld::ApplyMortarEvent(const NetDmEventPacket& ev) {
    if (ev.actorId >= cars_.size() || ev.targetId < 0 || ev.targetId >= kDM.mortarShells) return;
    DmProjectile* sh = nullptr;
    for (auto& pr : projectiles_) if (pr.active && pr.shell == ev.targetId && pr.ownerId == ev.actorId) sh = &pr;
    if (!sh) sh = &AddShell(cars_[ev.actorId], ev.targetId);
    sh->targetCarId = ev.victimId < cars_.size() ? static_cast<int>(ev.victimId) : -1;
    sh->goal        = { ev.px, ev.py, ev.pz };
    if (!sh->picked) { // Same clock as the host from here on
        sh->clock = kDM.mortarRiseSec + (ev.assistId == kPhaseAimed ? kDM.mortarFollowSec : 0.0f);
        sh->aim   = sh->goal;
    }
    sh->picked = true;
    sh->frozen = ev.assistId == kPhaseAimed;
}

DeathmatchWorld::MortarThreat DeathmatchWorld::GetMortarThreat(int carId) const {
    MortarThreat t{};
    if (carId < 0 || carId >= static_cast<int>(cars_.size()) || !cars_[static_cast<size_t>(carId)].alive) return t;
    const Vector3 at = cars_[static_cast<size_t>(carId)].pos;
    for (const auto& pr : projectiles_) {
        if (!pr.active || !pr.picked || pr.kind != DmWeaponKind::SuperOrbital) continue;
        const bool on = pr.targetCarId == carId, near = pr.frozen && std::hypot(pr.goal.x - at.x, pr.goal.z - at.z) < kDM.mortarSplashRadius && std::fabs(pr.goal.y - at.y) < 4.5f;
        if (!on && !near) continue;
        const float eta = std::max(0.0f, FlightSec() - pr.clock);
        t.chased = t.chased || on;
        t.inside = t.inside || near;
        ++t.count;
        if (t.count > 1 && eta >= t.eta) continue;
        t.eta = eta; t.goal = pr.goal; t.frozen = pr.frozen; t.id = pr.id - pr.shell;
    }
    return t;
}

// Bots: flares if they have some, or else the brakes, or the throttle when they were hardly moving. Some never look up
bool DeathmatchWorld::BotDodgesShell(const DmCar& car, float& maxSpeed, bool& flares) const {
    const MortarThreat t = GetMortarThreat(car.id);
    if (t.count == 0) return false;
    const uint32_t h = (static_cast<uint32_t>(car.id) * 2654435761u) ^ (static_cast<uint32_t>(t.id) * 1597334677u); // One draw for each bot and salvo
    const int d = std::clamp(difficulty_, 0, 2);
    if (static_cast<float>((h >> 8) & 0xFFu) / 256.0f > kDM.mortarBotSees[d]) return false;
    const float late = kDM.mortarBotReact[d] * (0.6f + 0.8f * static_cast<float>((h >> 16) & 0xFFu) / 256.0f);
    if (t.eta > kDM.mortarFrozenSec - late) return false;
    if (t.chased && car.flaresCooldown <= 0.0f && ((h >> 5) & 1u) != 0u) flares = true; // Every other time
    if (car.forwardSpeed > 14.0f) { maxSpeed = 0.0f; return false; }
    return true;
}

} // namespace game
