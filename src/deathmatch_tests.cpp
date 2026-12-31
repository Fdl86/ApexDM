#include "audio.h"
#include "autoscale.h"
#include "city_buildings.h"
#include "city_mesh.h"
#include "city_plan.h"
#include "deathmatch_tests.h"
#include "frame_pacer.h"
#include "renderer.h"

#include "city_arena.h"
#include "deathmatch.h"
#include "net.h"
#include "prop_models.h"
#include "update.h"
#include "raymath.h"

#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

namespace game {

namespace {

constexpr float kDt = 1.0f / 120.0f;
int g_failed = 0;

void Check(bool ok, const char* name, const char* fmt, ...) {
    char detail[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    if (!ok) ++g_failed;
    TraceLog(ok ? LOG_INFO : LOG_ERROR, "[DEATHMATCH-TEST] %s: %s [%s]", name, detail, ok ? "OK" : "FAIL");
}

Settings TestSettings(int cars = 6) {
    Settings s{};
    s.dmBotCount = cars;
    s.dmFormat = DmWinFormat::TimeAndKills;
    return s;
}

// Isolated duel: every car is parked far away, except the ones placed by the test
struct Rig {
    CityArena arena;
    DeathmatchWorld dm;
    Settings set = TestSettings();

    Rig() {
        arena.BuildCPUOnly(2077u);
        Reset();
    }
    void Reset() {
        dm.SetupMatch(arena, set, false);
        for (auto& c : dm.GetCarsMutable()) {
            c.isPlayer = true; // Driven by the (idle) player input: no AI interference
            Place(c.id, { -300.0f + 120.0f * static_cast<float>(c.id), 0.0f, 420.0f - 40.0f }, 0.0f);
        }
    }
    DmCar& Car(int i) { return dm.GetCarsMutable()[static_cast<size_t>(i)]; }
    void Place(int i, Vector3 p, float yaw) {
        DmCar& c = Car(i);
        c.pos = p; c.groundY = p.y; c.yaw = yaw; c.vel = { 0, 0, 0 };
        c.forwardSpeed = c.lateralSpeed = 0.0f;
        c.invulnTimer = 0.0f; c.hitCooldown = 0.0f;
    }
    void Run(float sec) {
        for (int i = 0; i < static_cast<int>(sec / kDt); ++i) dm.Step(kDt, arena, ControlInput{}, set);
    }
};

// One city examined from end to end: every road segment driven, every pad and tank in a free place
struct CityReport {
    bool     valid = false, same = false, roof = false, under = false, deck = false;
    int      buildings = 0, segs = 0, walls = 0, jumps = 0, pads = 0, props = 0, districts = 0;
    float    grade = 0.0f;
    size_t   canals = 0;
    Vector2  firstBad{ 0, 0 };
};

CityReport SurveyCity(uint32_t seed, DmCity city) {
    CityReport r{};
    CityArena a, twin;
    a.BuildCPUOnly(seed, city);
    twin.BuildCPUOnly(seed, city);
    const CityArenaValidation v = a.Validate();
    r.valid = !v.hasNaN && v.navConnected && v.ringReachable && v.tunnelsReachable && v.weaponPadCount == 14 && v.repairPadCount == 6 && v.plazaCount == 3 && v.explosiveCount >= 24;
    r.buildings = v.buildingCount;
    r.canals = a.GetCanalLines().size();
    r.same = a.GetBuildings().size() == twin.GetBuildings().size() && a.GetLightProps().size() == twin.GetLightProps().size() && a.GetNavNodes().size() == twin.GetNavNodes().size();
    for (size_t i = 0; r.same && i < a.GetBuildings().size(); ++i) {
        const CityBuilding &p = a.GetBuildings()[i], &q = twin.GetBuildings()[i];
        r.same = std::memcmp(&p.center, &q.center, sizeof(Vector3)) == 0 && p.height == q.height && p.halfW == q.halfW && p.style == q.style;
    }
    unsigned int seen = 0;
    for (int bx = 0; bx < 9; ++bx) for (int bz = 0; bz < 9; ++bz) seen |= 1u << static_cast<int>(a.DistrictOf(bx, bz));
    for (int k = 1; k <= 5; ++k) r.districts += (seen >> k) & 1u;
    for (const auto& n : a.GetNavNodes()) {
        for (int nb : n.neighbors) {
            const Vector3 to = a.GetNavNodes()[static_cast<size_t>(nb)].pos;
            const float len = Vector3Distance(n.pos, to);
            const int steps = std::max(1, static_cast<int>(len / 0.5f));
            float y = n.pos.y;
            bool wall = false, jump = false;
            for (int i = 1; i <= steps; ++i) {
                Vector3 p = Vector3Lerp(n.pos, to, static_cast<float>(i) / static_cast<float>(steps));
                p.y = y;
                const CityArenaSample s = a.SampleGroundAndWalls(p, kDM.carRadius, y);
                if (s.hitWall) wall = true;
                if (std::fabs(s.groundY - y) > 0.45f) jump = true;
                if ((wall || jump) && r.walls + r.jumps == 0) r.firstBad = a.ToPlan(p.x, p.z);
                y = s.groundY;
            }
            if (std::fabs(y - to.y) > 0.5f) jump = true;
            if (n.level == 0 && std::fabs(n.relY) < 0.1f && len > 8.0f) r.grade = std::max(r.grade, std::fabs(to.y - n.pos.y) / len * (a.GetNavNodes()[static_cast<size_t>(nb)].relY == 0.0f ? 1.0f : 0.0f));
            ++r.segs;
            if (wall) ++r.walls;
            if (jump) ++r.jumps;
        }
    }
    for (const auto& pd : a.GetPads()) {
        const CityArenaSample s = a.SampleGroundAndWalls(pd.pos, kDM.carRadius, pd.pos.y);
        if (s.hitWall || s.inWater || std::fabs(s.groundY - pd.pos.y) > 0.3f) ++r.pads;
    }
    for (const auto& ep : a.GetExplosiveProps()) {
        if (a.RelativeY(ep.pos) < -1.0f) continue; // Underground parking
        if (a.GroundKindAt(ep.pos.x, ep.pos.z) != CityArena::Ground::Street) ++r.props;
        for (const auto& b : a.GetBuildings()) if (b.DistanceTo(ep.pos.x, ep.pos.z) < ep.radius) ++r.props;
    }
    float hd = 0.0f; int hb = -1;
    r.roof  = a.RaycastLOS(a.ToWorld(60, 0, 1), a.ToWorld(60, 0, -6), hd, hb);
    r.under = a.RaycastLOS(a.ToWorld(30, 0, -5), a.ToWorld(-30, 0, -5), hd, hb);
    r.deck  = a.RaycastLOS(a.ToWorld(60, 420, 1), a.ToWorld(60, 420, 14), hd, hb);
    return r;
}

// The plan is drawn again at every match: many of them are examined, on all the cores. APEX_VILLES=n for more
void TestCity() {
    const char* more = std::getenv("APEX_VILLES");
    const int   plans = std::max(1, more ? std::atoi(more) : 40);
    for (const DmCity city : { DmCity::Neon, DmCity::Miami, DmCity::HongKong, DmCity::TestGrid }) {
        const int n = city == DmCity::TestGrid ? 1 : plans;
        auto seedOf = [](int k) { static const uint32_t kFixed[5] = { 2077u, 42u, 1u, 31337u, 99999u }; return k < 5 ? kFixed[k] : 1u + (static_cast<uint32_t>(k) * 2654435761u) % 99999u; };
        std::vector<CityReport> all(static_cast<size_t>(n));
        std::atomic<int> next{ 0 };
        std::vector<std::thread> workers;
        const unsigned int cores = std::clamp(std::thread::hardware_concurrency() / 2u, 1u, 8u);
        for (unsigned int w = 0; w < cores; ++w) workers.emplace_back([&]() { for (int i = next++; i < n; i = next++) all[static_cast<size_t>(i)] = SurveyCity(seedOf(i), city); });
        for (std::thread& w : workers) w.join();
        int bad = 0, unlike = 0, walls = 0, jumps = 0, segs = 0, pads = 0, props = 0, rays = 0, few = 9, wet = 0, hilly = 0, minB = 9999, maxB = 0, firstBad = -1;
        float grade = 0.0f;
        for (int i = 0; i < n; ++i) {
            const CityReport& r = all[static_cast<size_t>(i)];
            bad += r.valid ? 0 : 1; unlike += r.same ? 0 : 1; walls += r.walls; jumps += r.jumps; segs += r.segs; pads += r.pads; props += r.props;
            rays += (r.roof && !r.under && r.deck) ? 0 : 1; few = std::min(few, r.districts); wet += r.canals > 0 ? 1 : 0; hilly += r.grade > 0.02f ? 1 : 0;
            minB = std::min(minB, r.buildings); maxB = std::max(maxB, r.buildings); grade = std::max(grade, r.grade);
            if (firstBad < 0 && (!r.valid || !r.same || r.walls + r.jumps + r.pads + r.props > 0)) firstBad = i;
        }
        Check(bad == 0 && unlike == 0 && minB >= 120 && (city == DmCity::TestGrid || few == 5), "VILLE", "%s : %d plans, immeubles=%d..%d, invalides=%d, differents d'un PC a l'autre=%d, quartiers>=%d, avec canaux=%d, en pente=%d (%.0f %%)",
              DmCityLabel(city), n, minB, maxB, bad, unlike, few, wet, hilly, grade * 100.0f);
        const Vector2 at = firstBad < 0 ? Vector2{ 0, 0 } : all[static_cast<size_t>(firstBad)].firstBad;
        Check(walls == 0 && jumps == 0, "ROUTES", "%s : %d troncons, bloques=%d, trous=%d (premier: ville %u, plan %.0f %.0f)", DmCityLabel(city), segs, walls, jumps, firstBad < 0 ? 0u : seedOf(firstBad), at.x, at.y);
        Check(pads == 0 && props == 0 && rays == 0, "PLACEMENT", "%s : pads=%d props=%d plafonds, tunnels et rocades=%d", DmCityLabel(city), pads, props, rays);
    }
}

void TestDriving(Rig& r) {
    r.Reset();
    // Straight line then right turn: the car must reach a sane speed and turn to its right-hand side
    r.Place(0, { -60.0f, 0.0f, -290.0f }, 0.0f);
    for (int i = 1; i < 6; ++i) r.Car(i).isRemoteHuman = false;
    ControlInput in{};
    in.throttle = 1.0f;
    for (int i = 0; i < 360; ++i) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
    const float v = r.Car(0).forwardSpeed, x0 = r.Car(0).pos.x;
    in.steer = 1.0f;
    for (int i = 0; i < 40; ++i) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
    const float side = r.Car(0).pos.x - x0; // Facing +Z, the right-hand side is -X
    Check(v > 38.0f && v < 56.0f && side < -0.3f, "CONDUITE", "vitesse 3s=%.1f m/s, virage a droite dx=%.2f m", v, side);

    // Full speed against a wall: stopped by it, light damage, never inside
    r.Reset();
    r.Place(0, { 480.0f, 0.0f, 60.0f }, PI * 0.5f);
    r.Car(0).forwardSpeed = 70.0f;
    in.steer = 0.0f;
    for (int i = 0; i < 240; ++i) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
    const DmCar& c = r.Car(0);
    Check(c.alive && c.hp < c.maxHp && c.hp > c.maxHp * 0.5f && c.pos.x < kDM.arenaHalfExtent, "MUR",
          "PV=%.0f/%.0f x=%.1f", c.hp, c.maxHp, c.pos.x);

    // Broken ramp: the car takes off from the ring road and lands on the avenue
    r.Reset();
    r.Place(0, { -300.0f, 10.5f, -426.0f }, 0.0f);
    r.Car(0).forwardSpeed = 40.0f;
    float airTime = 0.0f, maxY = 0.0f;
    for (int i = 0; i < 480; ++i) {
        r.dm.UpdateCarForTest(0, in, r.arena, kDt);
        if (r.Car(0).airborne) airTime += kDt;
        maxY = std::max(maxY, r.Car(0).pos.y);
    }
    Check(airTime > 0.5f && maxY > 12.0f && r.Car(0).pos.y < 0.5f, "TREMPLIN", "vol=%.2f s, hauteur max=%.1f m, fin y=%.1f",
          airTime, maxY, r.Car(0).pos.y);
}

// Reckless driving into every wall of the three cities: no jump, nobody thrown out or killed by a wall, nobody stuck for long
void TestWalls() {
    struct Result { float worst = 0.0f, worstPinned = 0.0f; Vector2 p{ 0, 0 }, q{ 0, 0 }; float y = 0.0f, qy = 0.0f; int jumps = 0, deaths = 0, pinned = 0; };
    static const uint32_t kSeeds[6] = { 2077u, 42u, 31337u, 555u, 8128u, 60013u };
    const char* only = std::getenv("APEX_VILLE"); // One seed to look at closely
    Result all[3][6];
    auto run = [&](int which, int plan) {
        const DmCity city = static_cast<DmCity>(which);
        Result& res = all[which][plan];
        CityArena a;
        a.BuildCPUOnly(only ? static_cast<uint32_t>(std::atoi(only)) : kSeeds[plan], city);
        Settings st = TestSettings();
        st.dmCity = city;
        DeathmatchWorld dm;
        dm.SetupMatch(a, st, false);
        auto& c = dm.GetCarsMutable()[0];
        const auto& nodes = a.GetNavNodes();
        uint32_t rng = 9241u;
        float worst = 0.0f, worstPinned = 0.0f;
        Vector3 at{}, pinnedAt{};
        int jumps = 0, deaths = 0, pinned = 0;
        constexpr int kRuns = 140;
        for (int run = 0; run < kRuns; ++run) {
            const auto& n = nodes[RngNext(rng) % nodes.size()];
            c.alive = true; c.hp = c.maxHp; c.invulnTimer = 0.0f;
            dm.PlaceCarForTest(0, n.pos, Rng01(rng) * 6.283f);
            ControlInput in{};
            in.throttle = 1.0f;
            float still = 0.0f;
            for (int i = 0; i < 120 * 8 && c.alive; ++i) {
                if (i % 80 == 0) in.steer = RngRange(rng, -1.0f, 1.0f) * ((RngNext(rng) & 1u) ? 1.0f : 0.15f);
                if (i % 240 == 200) c.impulse = { RngRange(rng, -22.0f, 22.0f), 0.0f, RngRange(rng, -22.0f, 22.0f) }; // Rammed by somebody
                const Vector3 before = c.pos;
                const float cool = c.resetCooldown;
                dm.UpdateCarForTest(0, in, a, kDt);
                dm.AudioEvents().Clear();
                if (!c.alive) { ++deaths; at = c.pos; break; }
                if (c.resetCooldown > cool) continue; // Put back on the road (canal)
                const float d = std::hypot(c.pos.x - before.x, c.pos.z - before.z), excess = d - 75.0f * kDt;
                if (excess > worst) { worst = excess; at = before; }
                if (excess > 0.8f) ++jumps;
                still = (d < 0.8f * kDt) ? still + kDt : 0.0f;
                if (still > worstPinned) { worstPinned = still; pinnedAt = c.pos; }
                if (still > 3.0f) { ++pinned; still = 0.0f; }
            }
        }
        res = { worst, worstPinned, a.ToPlan(at.x, at.z), a.ToPlan(pinnedAt.x, pinnedAt.z), a.RelativeY(at), a.RelativeY(pinnedAt), jumps, deaths, pinned };
    };
    std::vector<std::thread> workers;
    std::atomic<int> next{ 0 };
    for (int w = 0; w < 6; ++w) workers.emplace_back([&]() { for (int i = next++; i < 18; i = next++) run(i / 6, i % 6); });
    for (std::thread& w : workers) w.join();
    for (int c = 0; c < 3; ++c) {
        int jumps = 0, deaths = 0, pinned = 0;
        for (int k = 0; k < 6; ++k) {
            const Result& r = all[c][k];
            jumps += r.jumps; deaths += r.deaths; pinned += r.pinned;
            if (r.jumps + r.deaths + r.pinned > 0) std::printf("    ville %u : sauts=%d (pire %.1f m en %.0f %.1f %.0f), morts=%d, coinces=%d (pire %.1f s en %.0f %.1f %.0f)\n", kSeeds[k], r.jumps, r.worst, r.p.x, r.y, r.p.y, r.deaths, r.pinned, r.worstPinned, r.q.x, r.qy, r.q.y);
        }
        Check(jumps == 0 && deaths == 0 && pinned == 0, "MURS", "%s : 6 plans x 140 essais, sauts=%d, morts=%d, coinces=%d", DmCityLabel(static_cast<DmCity>(c)), jumps, deaths, pinned);
    }
}

int FindBuilding(const CityArena& a, bool tall) {
    for (size_t i = 0; i < a.GetBuildings().size(); ++i) {
        const auto& b = a.GetBuildings()[i];
        if ((b.maxHp > kDM.buildingMedHp) == tall && b.blockX > 1 && b.blockX < 7 && b.blockZ > 1 && b.blockZ < 7) return static_cast<int>(i);
    }
    return 0;
}

void TestDestruction(Rig& r) {
    r.Reset();
    const int bi = FindBuilding(r.arena, false);
    const CityBuilding b0 = r.arena.GetBuildings()[static_cast<size_t>(bi)];
    // Rocket shot from the avenue on the -X side of the building's block, straight at the facade
    const float faceX = b0.center.x - b0.halfW;
    r.Place(0, { faceX - 6.0f, 0.0f, b0.center.z }, PI * 0.5f);
    r.Car(0).secondaryWeapon = DmWeaponKind::Rockets;
    r.Car(0).secondaryAmmo = 4;
    r.dm.FireSecondary(r.Car(0), r.arena, false);
    r.Run(0.3f);
    const bool collapsing = r.arena.GetBuildings()[static_cast<size_t>(bi)].state == CityBuildingState::Collapsing;
    r.Place(0, { -300.0f, 0.0f, 0.0f }, 0.0f);
    r.Place(1, { faceX - 3.0f, 0.0f, b0.center.z }, 0.0f); // Caught in the crush zone
    const float shaking = -r.arena.GetBuildings()[static_cast<size_t>(bi)].collapseTimer, stands = r.arena.GetBuildings()[static_cast<size_t>(bi)].yOffset;
    const bool delayed = shaking > 0.0f && stands > -0.01f && r.arena.GetBuildings()[static_cast<size_t>(bi)].collapseDelay >= kDM.trembleMinSec && r.arena.GetBuildings()[static_cast<size_t>(bi)].collapseDelay <= kDM.trembleMaxSec;
    r.Run(5.0f + kDM.trembleMaxSec); // Includes the killcam slow motion
    const auto& b1 = r.arena.GetBuildings()[static_cast<size_t>(bi)];
    const CityArenaSample s = r.arena.SampleGroundAndWalls(b0.center, kDM.carRadius, 1.2f);
    Check(collapsing && delayed && b1.state == CityBuildingState::Rubble && s.groundY > 1.5f && r.Car(0).buildingsCollapsed >= 1,
          "IMMEUBLE", "effondrement=%d, tremble %.1f s avant la chute, gravats=%d hauteur=%.1f m", collapsing ? 1 : 0, b1.collapseDelay, b1.state == CityBuildingState::Rubble ? 1 : 0, s.groundY);
    Check(r.Car(1).deaths == 1 && r.Car(0).kills == 1 && r.Car(0).score == kDM.ptsEnvironmental, "KILL ENVIRONNEMENT",
          "morts=%d kills=%d score=%d", r.Car(1).deaths, r.Car(0).kills, r.Car(0).score);

    // Chain reaction: one prop hit by the gatling sets off its neighbours, the shooter gets the kill
    r.Reset();
    auto& props = r.arena.GetExplosiveProps();
    const Vector3 pp = props[0].pos;
    r.Place(2, { pp.x, 0.0f, pp.z + 7.0f }, 0.0f);
    r.Car(2).hp = 40.0f;
    r.arena.DamageExplosiveProp(0, kDM.propHp, 0);
    r.Run(0.16f);
    const bool first = props[0].state == ExplosivePropState::Exploded;
    r.Run(0.6f);
    int blown = 0;
    for (int i = 0; i < 4; ++i) if (props[static_cast<size_t>(i)].state == ExplosivePropState::Exploded) ++blown;
    Check(first && blown == 4 && r.Car(0).kills == 1, "REACTION EN CHAINE", "premier=%d explosees=%d/4 kill attribue=%d", first ? 1 : 0, blown, r.Car(0).kills);
}

void TestLock(Rig& r) {
    // Target at 40 degrees: out of the old cone, but well inside the screen; the one behind stays out of reach
    r.Reset();
    for (int i = 0; i < 6; ++i) r.Place(i, { -400.0f + 60.0f * static_cast<float>(i), 0.0f, 505.0f }, 0.0f);
    r.Place(0, { 0.0f, 0.0f, -30.0f }, 0.0f);
    r.Car(0).secondaryWeapon = DmWeaponKind::HomingMissiles;
    r.Car(0).secondaryAmmo = 2;
    auto tryLock = [&](Vector3 at) {
        r.Car(0).missileLockId = -1; r.Car(0).missileLockProg = 0.0f;
        r.Place(1, at, 0.0f);
        r.dm.SetPlayerView({ 0.0f, 3.0f, -37.0f }, { 0.0f, 1.5f, -20.0f }, 62.0f, 16.0f / 9.0f);
        for (int i = 0; i < 180; ++i) r.dm.UpdateCarForTest(0, ControlInput{}, r.arena, kDt);
        return r.Car(0).missileLockId == 1 && r.Car(0).missileLockProg >= 0.99f;
    };
    const bool edge = tryLock({ 17.0f, 0.0f, -9.0f }), behind = tryLock({ 0.0f, 0.0f, -48.0f });
    Check(edge && !behind, "VERROUILLAGE", "cible au bord de l'ecran=%d, derriere=%d", edge ? 1 : 0, behind ? 1 : 0);
}

void TestWeapons(Rig& r) {
    // Nitro ram
    r.Reset();
    r.Place(0, { -60.0f, 0.0f, -100.0f }, 0.0f);
    r.Place(1, { -60.0f, 0.0f, -88.0f }, 0.0f);
    r.Car(0).secondaryWeapon = DmWeaponKind::NitroRam;
    r.Car(0).secondaryAmmo = 1;
    r.Car(0).forwardSpeed = 60.0f;
    r.dm.FireSecondary(r.Car(0), r.arena, false);
    const float hpA = r.Car(0).hp, hpB = r.Car(1).hp = r.Car(1).maxHp;
    float push = 0.0f;
    for (int i = 0; i < 60; ++i) { r.Run(kDt * 1.5f); push = std::max(push, Vector3Length(r.Car(1).impulse)); }
    Check(r.Car(0).hp >= hpA && hpB - r.Car(1).hp >= 90.0f && push > 20.0f, "BELIER NITRO", "attaquant -%.0f PV, cible -%.0f PV, projection=%.0f m/s",
          hpA - r.Car(0).hp, hpB - r.Car(1).hp, push);

    // EMP
    r.Reset();
    r.Place(0, { 0.0f, 0.0f, 0.0f }, 0.0f);
    r.Place(1, { 15.0f, 0.0f, 0.0f }, 0.0f);
    r.Place(2, { 0.0f, 0.0f, -30.0f }, 0.0f);
    r.dm.TriggerEmpWave(r.Car(0), r.arena);
    const float hpBefore = r.Car(0).hp;
    r.Car(1).yaw = -PI * 0.5f;
    r.dm.FireGatling(r.Car(1), r.arena, false);
    ControlInput in{};
    in.throttle = 1.0f;
    r.Car(1).forwardSpeed = 70.0f;
    for (int i = 0; i < 240; ++i) r.dm.UpdateCarForTest(1, in, r.arena, kDt);
    const float cap = kDM.archetypes[static_cast<int>(r.Car(1).archetype)].topSpeed * kDM.empSpeedCapFrac;
    Check(r.Car(2).empTimer <= 0.0f && r.Car(0).hp >= hpBefore && r.Car(1).forwardSpeed <= cap + 0.5f && r.Car(1).empTimer > 0.0f,
          "EMP", "vitesse=%.1f (plafond %.1f), hors rayon intact=%d, arme bloquee=%d", r.Car(1).forwardSpeed, cap,
          r.Car(2).empTimer <= 0.0f ? 1 : 0, r.Car(0).hp >= hpBefore ? 1 : 0);

    // Homing missile, without then with flares
    float left[2] = { 0, 0 };
    for (int pass = 0; pass < 2; ++pass) {
        r.Reset();
        r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f);
        r.Place(1, { -56.0f, 0.0f, -70.0f }, 0.0f);
        r.Car(0).secondaryWeapon = DmWeaponKind::HomingMissiles;
        r.Car(0).secondaryAmmo = 2;
        r.Run(1.2f);
        const bool locked = r.Car(0).missileLockProg >= 0.99f && r.Car(0).missileLockId == 1;
        const float hp0 = r.Car(1).hp;
        r.dm.FireSecondary(r.Car(0), r.arena, false);
        r.Run(0.30f);
        const bool warned = r.Car(1).missileWarning;
        if (pass == 1) { ControlInput fl{}; fl.useFlares = true; r.dm.UpdateCarForTest(1, fl, r.arena, kDt); } // First pass: nothing pressed, so no flares
        r.Run(2.0f);
        left[pass] = (locked && warned) ? hp0 - r.Car(1).hp : -1.0f;
    }
    Check(left[0] >= kDM.missileDirectDmg - 1.0f && left[1] >= 0.0f && left[1] < 1.0f, "MISSILE / FLARES",
          "degats sans leurre=%.0f, avec leurre=%.0f", left[0], left[1]);

    // Flares at the last moment: the missile goes back to its owner, and counts for the one it was meant for. Earlier it is only lured
    {
        float hurt[2] = { 0, 0 }; int owner[2] = { -1, -1 }; float when[2] = { 0, 0 };
        for (int pass = 0; pass < 2; ++pass) {
            r.Reset();
            r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f);
            r.Place(1, { -60.0f, 0.0f, -50.0f }, 0.0f);
            r.Car(0).secondaryWeapon = DmWeaponKind::HomingMissiles;
            r.Car(0).secondaryAmmo = 1;
            r.Run(1.2f);
            const float hp0 = r.Car(0).hp;
            r.dm.FireSecondary(r.Car(0), r.arena, false);
            const float limit = pass ? kDM.flaresReturnSec - 0.1f : kDM.flaresReturnSec + 0.3f;
            for (int i = 0; i < 240 && r.Car(1).missileEta > limit; ++i) r.Run(kDt * 1.01f);
            when[pass] = r.Car(1).missileEta;
            ControlInput fl{}; fl.useFlares = true;
            r.dm.UpdateCarForTest(1, fl, r.arena, kDt);
            for (const auto& pr : r.dm.GetProjectiles()) if (pr.active) owner[pass] = pr.ownerId;
            r.Run(3.0f);
            hurt[pass] = hp0 - r.Car(0).hp;
        }
        Check(hurt[0] < 1.0f && owner[0] == 0 && hurt[1] >= kDM.missileDirectDmg - 1.0f && owner[1] == 1, "RENVOI DU MISSILE",
              "leurres a %.2f s : tireur -%.0f PV ; a %.2f s : tireur -%.0f PV, missile au defenseur=%d", when[0], hurt[0], when[1], hurt[1], owner[1] == 1);
    }

    // A missile hits whoever does nothing or runs straight ahead; a hard turn when it arrives throws it off
    {
        int hits[3] = { 0, 0, 0 }; const int tries = 12;
        for (int kind = 0; kind < 3; ++kind) for (int k = 0; k < tries; ++k) {
            r.Reset(); r.dm.ClearTrafficForTest();
            const float side = (k & 1) ? 1.0f : -1.0f;
            r.Place(0, { -60.0f + side * 2.0f, 0.0f, -170.0f + 4.0f * static_cast<float>(k / 2) }, 0.0f);
            r.Place(1, { -60.0f, 0.0f, kind ? -115.0f : -70.0f }, 0.0f);
            if (kind) { r.Car(1).vel = { 0.0f, 0.0f, 45.0f }; r.Car(1).forwardSpeed = 45.0f; }
            r.Car(0).secondaryWeapon = DmWeaponKind::HomingMissiles; r.Car(0).secondaryAmmo = 1;
            r.Car(0).missileLockId = 1; r.Car(0).missileLockProg = 1.0f;
            const float hp0 = r.Car(1).hp;
            r.dm.FireSecondary(r.Car(0), r.arena, false);
            for (int i = 0; i < 120 * 5 && !r.dm.GetProjectiles().empty(); ++i) {
                ControlInput in{};
                if (kind) in.throttle = 1.0f;
                if (kind == 2 && r.Car(1).missileEta < 0.7f) { in.steer = side; in.handbrake = true; in.throttle = 0.4f; }
                r.dm.UpdateCarForTest(1, in, r.arena, kDt);
                r.dm.StepProjectilesForTest(r.arena, kDt);
            }
            if (hp0 - r.Car(1).hp > 40.0f) ++hits[kind];
        }
        Check(hits[0] == tries && hits[1] >= tries - 1 && hits[2] <= tries / 2, "ESQUIVE", "touchees sur %d : a l'arret %d, tout droit %d, virage serre au dernier moment %d", tries, hits[0], hits[1], hits[2]);
    }

    // Kill cam: wreck, then killer, and nothing else until the car is back; around the wreck all along without a killer
    {
        std::string seen[2];
        for (int k = 0; k < 2; ++k) {
            r.Reset();
            DmCar& me = r.dm.GetPlayerMutable();
            const int other = me.id == 1 ? 2 : 1;
            r.Place(me.id, { -60.0f, 0.0f, -170.0f }, 0.0f);
            r.dm.ApplyDamageToCar(me, 999.0f, k == 0 ? other : -1, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
            for (int i = 0; i < 120 * 8; ++i) {
                const char v = static_cast<char>('0' + r.dm.GetKillcamView());
                if (seen[k].empty() || seen[k].back() != v) seen[k] += v;
                if (me.alive) break;
                r.Run(kDt);
            }
        }
        Check(seen[0] == "120" && seen[1] == "10", "KILL CAM", "vues jusqu'au retour : %s avec un tueur, %s sans (1 = epave, 2 = tueur, 0 = de retour)", seen[0].c_str(), seen[1].c_str());
    }

    // First start: nobody moves nor fires for three seconds, the clock waits, the protection starts at GO
    {
        r.Reset();
        r.dm.BeginCountdown();
        const float clock0 = r.dm.GetTimeRemaining();
        std::vector<Vector3> p0;
        for (const auto& c : r.dm.GetCars()) p0.push_back(c.pos);
        ControlInput go{};
        go.throttle = 1.0f; go.firePrimary = true;
        float moved = 0.0f, t = 0.0f;
        bool  shot = false;
        while (r.dm.GetCountdown() > 0.0f && t < 10.0f) {
            go.firePrimary = r.dm.GetCountdown() > 0.05f; // Shooting ends the protection
            r.dm.Step(kDt, r.arena, go, r.set);
            t += kDt;
            shot = shot || r.dm.GetPlayer().gatlingHeat > 0.0f;
            if (r.dm.GetCountdown() > 0.0f) for (size_t i = 0; i < p0.size(); ++i) moved = std::max(moved, std::hypot(r.dm.GetCars()[i].pos.x - p0[i].x, r.dm.GetCars()[i].pos.z - p0[i].z));
        }
        const float clock1 = r.dm.GetTimeRemaining(), guard = r.dm.GetPlayer().invulnTimer;
        for (int i = 0; i < 120; ++i) r.dm.Step(kDt, r.arena, go, r.set);
        const Vector3 me = r.dm.GetPlayer().pos;
        const float ran = std::hypot(me.x - p0[static_cast<size_t>(r.dm.GetPlayer().id)].x, me.z - p0[static_cast<size_t>(r.dm.GetPlayer().id)].z);
        Check(std::fabs(t - 3.0f) < 0.05f && moved < 0.5f && !shot && clock0 - clock1 < 0.05f && guard > 2.4f && ran > 3.0f, "COMPTE A REBOURS",
              "depart apres %.2f s, voitures bougees de %.2f m avant, tir avant=%d, chrono perdu=%.2f s, protection=%.1f s, %.0f m dans la seconde suivante", t, moved, shot ? 1 : 0, clock0 - clock1, guard, ran);
    }

    // Direct hits needed on each car, from the front: two, never one, never three
    int need[2][3] = {};
    for (int w = 0; w < 2; ++w) {
        for (int k = 0; k < 3; ++k) {
            r.Reset();
            r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f);
            r.Place(1, { -60.0f, 0.0f, -135.0f }, PI);
            r.Car(1).archetype = static_cast<DmArchetype>(k);
            r.Car(1).hp = r.Car(1).maxHp = kDM.archetypes[k].maxHp;
            while (r.Car(1).alive && need[w][k] < 6) {
                r.Place(1, { -60.0f, 0.0f, -135.0f }, PI);
                r.Car(0).secondaryWeapon = w ? DmWeaponKind::HomingMissiles : DmWeaponKind::Rockets;
                r.Car(0).secondaryAmmo = 3; r.Car(0).secondaryCd = 0.0f;
                r.dm.FireSecondary(r.Car(0), r.arena, false);
                r.Run(0.9f);
                ++need[w][k];
            }
        }
    }
    bool two = true;
    for (const auto& w : need) for (int h : w) two = two && h == 2;
    Check(two, "COUPS DIRECTS", "roquettes : Interceptor %d, Muscle %d, Juggernaut %d ; missiles : %d, %d, %d", need[0][0], need[0][1], need[0][2], need[1][0], need[1][1], need[1][2]);

    // The cannon must answer in every state but overheated or under EMP
    {
        ControlInput shoot{}; shoot.firePrimary = true;
        auto shots = [&]() { int n = 0; for (int i = 0; i < 60; ++i) { r.dm.UpdateCarForTest(0, shoot, r.arena, kDt); n += r.Car(0).sinceShot < kDt * 0.5f; } return n; };
        int got[8] = {};
        for (int k = 0; k < 8; ++k) {
            r.Reset();
            r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f);
            DmCar& c = r.Car(0);
            if (k == 1) c.flipTimer = 2.0f;
            if (k == 2) { c.nitro = 1.0f; c.nitroRamTimer = 1.0f; }
            if (k == 3) c.invulnTimer = 3.0f;
            if (k == 4) c.bulldozeTimer = 1.0f;
            if (k == 5) { c.overheatTimer = 0.2f; c.gatlingHeat = 100.0f; for (int i = 0; i < 30; ++i) r.dm.UpdateCarForTest(0, shoot, r.arena, kDt); }
            if (k == 6) c.overheatTimer = 2.0f;
            if (k == 7) c.empTimer = 2.0f;
            got[k] = shots();
        }
        bool ok = got[6] == 0 && got[7] == 0;
        for (int k = 0; k < 6; ++k) ok = ok && got[k] >= 6;
        Check(ok, "TIR GATLING", "tirs en 0.5 s : normal %d, sur le toit %d, belier %d, apparition %d, bulldozer %d, apres surchauffe %d | surchauffe %d, EMP %d", got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7]);
    }

    // Gatling semi-aimbot cone and heat
    r.Reset();
    r.Place(0, { -60.0f, 0.0f, -100.0f }, 0.0f);
    const float d = 40.0f;
    Vector3 tp{};
    r.Place(1, { -60.0f + d * std::sin(16.0f * DEG2RAD), 0.0f, -100.0f + d * std::cos(16.0f * DEG2RAD) }, 0.0f);
    const int in18 = r.dm.FindSemiAimbotTarget(r.Car(0), r.arena, kDM.gatlingRange, kDM.gatlingConeCos, tp);
    r.Place(1, { -60.0f + d * std::sin(20.0f * DEG2RAD), 0.0f, -100.0f + d * std::cos(20.0f * DEG2RAD) }, 0.0f);
    const int out18 = r.dm.FindSemiAimbotTarget(r.Car(0), r.arena, kDM.gatlingRange, kDM.gatlingConeCos, tp);
    r.Place(1, { -60.0f, 0.0f, -100.0f + d }, 0.0f);
    r.Car(1).hp = r.Car(1).maxHp = 1000.0f;
    in = ControlInput{};
    in.firePrimary = true;
    for (int i = 0; i < 120; ++i) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
    const float dps = 1000.0f - r.Car(1).hp;
    float burst = 1.0f;
    for (; burst < 9.0f && r.Car(0).overheatTimer <= 0.0f; burst += kDt) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
    const float dpsRef = kDM.gatlingCarDmg * kDM.gatlingRateHz;
    Check(in18 == 1 && out18 == -1 && dps > dpsRef * 0.9f && dps < dpsRef * 1.1f && burst > 3.9f && burst < 4.5f, "GATLING",
          "16 deg=%d, 20 deg=%d, degats/s=%.0f, surchauffe apres %.1f s de tir", in18, out18, dps, burst);

    // Time to kill with every bullet on target, for each archetype, up close then near maximum range
    float ttk[2][3] = {};
    for (int pass = 0; pass < 2; ++pass) {
        for (int k = 0; k < 3; ++k) {
            r.Reset();
            r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f);
            r.Place(1, { -60.0f, 0.0f, -170.0f + (pass == 0 ? 30.0f : 60.0f) }, PI); // Face to face
            r.Car(1).archetype = static_cast<DmArchetype>(k);
            r.Car(1).hp = r.Car(1).maxHp = kDM.archetypes[k].maxHp;
            int steps = 0;
            for (; steps < 1800 && r.Car(1).alive; ++steps) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
            ttk[pass][k] = static_cast<float>(steps) * kDt;
        }
    }
    r.Reset();
    r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f);
    r.Place(1, { -60.0f, 0.0f, -140.0f }, 0.0f);
    r.Car(1).archetype = DmArchetype::Juggernaut;
    r.Car(1).hp = r.Car(1).maxHp = kDM.archetypes[2].maxHp;
    int behind = 0;
    for (; behind < 1800 && r.Car(1).alive; ++behind) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
    Check(static_cast<float>(behind) * kDt > 2.6f && static_cast<float>(behind) * kDt < 3.4f, "POINT FAIBLE", "Juggernaut detruit par derriere en %.1f s", static_cast<float>(behind) * kDt);
    Check(ttk[0][0] > 2.3f && ttk[0][0] < 2.9f && ttk[0][1] > 3.1f && ttk[0][1] < 3.9f && ttk[0][2] > 6.5f && ttk[0][2] < 8.0f && // The Juggernaut outlasts a burst from the front
          ttk[1][0] > ttk[0][0] * 1.15f && ttk[1][0] < 3.6f, "TTK GATLING", "30 m : %.1f / %.1f / %.1f s, 60 m : %.1f / %.1f / %.1f s",
          ttk[0][0], ttk[0][1], ttk[0][2], ttk[1][0], ttk[1][1], ttk[1][2]);

    // The player is told where the bullets come from
    r.Reset();
    r.Car(0).invulnTimer = 0.0f;
    r.dm.ApplyDamageToCar(r.Car(0), 3.5f, 1, DmWeaponKind::None, r.arena, { 0, 0, 1 });
    const auto& hits = r.dm.GetHitIndicators();
    Check(hits.size() == 1 && hits[0].attackerId == 1 && r.dm.GetPostFx().hitFlash > 0.0f && r.dm.AudioEvents().bulletHit,
          "IMPACT RECU", "indicateurs=%d, flash=%.2f", static_cast<int>(hits.size()), r.dm.GetPostFx().hitFlash);

    // Mine: harmless for its owner, 90 HP for the others; suicide rule with an own rocket
    r.Reset();
    r.Place(0, { -60.0f, 0.0f, -100.0f }, 0.0f);
    r.Car(0).secondaryWeapon = DmWeaponKind::Mines;
    r.Car(0).secondaryAmmo = 3;
    r.dm.FireSecondary(r.Car(0), r.arena, false);
    r.Run(1.0f);
    const bool ownerSafe = r.dm.GetMines().size() == 1 && r.Car(0).hp >= r.Car(0).maxHp;
    const Vector3 mp = r.dm.GetMines().empty() ? Vector3{ 0, 0, 0 } : r.dm.GetMines()[0].pos;
    r.Place(0, { -60.0f, 0.0f, -60.0f }, 0.0f);
    r.Place(1, { mp.x, 0.0f, mp.z - 1.0f }, 0.0f);
    r.Car(1).hp = 60.0f;
    r.Run(0.1f);
    Check(ownerSafe && r.Car(0).mineKills == 1 && r.Car(1).deaths == 1, "MINE", "poseur intact=%d, kills mine=%d", ownerSafe ? 1 : 0, r.Car(0).mineKills);

    // Warning beep: only for the mine of another car, on the way of the player and close in time
    r.Reset();
    r.Place(1, { -60.0f, 0.0f, -100.0f }, 0.0f);
    r.Car(1).secondaryWeapon = DmWeaponKind::Mines;
    r.Car(1).secondaryAmmo = 1;
    r.dm.FireSecondary(r.Car(1), r.arena, false);
    const Vector3 trap = r.dm.GetMines().empty() ? Vector3{ 0, 0, 0 } : r.dm.GetMines()[0].pos;
    r.Car(0).invulnTimer = 0.0f;
    auto threat = [&](float side, float back, float vz) { r.Car(0).pos = { trap.x + side, trap.y, trap.z - back }; r.Car(0).vel = { 0.0f, 0.0f, vz }; return r.dm.GetMineThreat(); };
    const float ahead = threat(0.0f, 30.0f, 20.0f), away = threat(0.0f, 30.0f, -20.0f), aside = threat(8.0f, 30.0f, 20.0f), late = threat(0.0f, 100.0f, 20.0f);
    Check(ahead > 1.0f && ahead < 1.6f && away > 90.0f && aside > 90.0f && late > 90.0f, "ALERTE MINE", "devant %.1f s, dos tourne %.0f, a cote %.0f, trop loin %.0f", ahead, away, aside, late);

    // Sounds: close = full and sharp, far = faint and muffled, then nothing; and on the right side
    const Vector3 ear{ 0, 0, 0 }, right{ 1, 0, 0 };
    const SoundMix hereS = MixSound({ 0, 0, 10 }, kDM.reachBlast, ear, right), midS = MixSound({ 100, 0, 0 }, kDM.reachBlast, ear, right), farS = MixSound({ -200, 0, 0 }, kDM.reachBlast, ear, right), goneS = MixSound({ 0, 0, 270 }, kDM.reachBlast, ear, right);
    DmSoundAt spots; spots.Add({ 0, 0, 0 }); spots.Add({ 1, 0, 0 }); spots.Add({ 50, 0, 0 });
    Check(hereS.gain > 0.99f && hereS.dull < 0.01f && midS.gain < 0.6f && midS.gain > farS.gain && farS.gain > 0.0f && farS.gain < 0.1f && farS.dull > 0.95f && goneS.gain <= 0.0f &&
          midS.pan < 0.15f && farS.pan > 0.85f && std::fabs(hereS.pan - 0.5f) < 0.01f && spots.count == 2,
          "SON PLACE", "10 m %.2f, 100 m %.2f, 200 m %.2f (sourd %.2f), 270 m %.2f", hereS.gain, midS.gain, farS.gain, farS.dull, goneS.gain);
}

// Voice: nothing leaves the microphone without the consent of the player, nor when it is cut, nor out of the window
void TestVoice() {
    constexpr uint32_t kRate = 48000, kBlock = 480;
    constexpr float    kStep = 0.01f;
    struct Out { float mic = 0.0f; bool open = false; int flags = 0; };
    Settings s;
    s.voiceConsent = 1; s.voiceMode = VoiceMode::Open;
    VoiceFrame f;
    f.localSlot = 0; f.connected = true; f.inMatch = true;
    f.flags[1] = VoiceFlagOn | VoiceFlagKill; f.flags[2] = VoiceFlagOn | VoiceFlagTalk; f.distance[1] = 300.0f; f.distance[2] = 10.0f;
    auto run = [&](VoiceChat& v, const Settings& set, const VoiceFrame& fr, float sec) { // Somebody speaks loud during all this time: what is left at the end
        Out o;
        std::vector<int16_t> block(kBlock);
        for (float t = 0.0f; t < sec; t += kStep) {
            v.Update(set, fr, kStep);
            for (uint32_t i = 0; i < kBlock; ++i) block[i] = (i / 24) % 2 ? 9000 : -9000;
            v.FilterMic(block.data(), kBlock, kRate, 1);
        }
        for (int16_t x : block) o.mic = std::max(o.mic, std::fabs(static_cast<float>(x)));
        o.open = v.MicOpen(); o.flags = v.LocalFlags();
        return o;
    };
    auto fresh = [&](const Settings& set, const VoiceFrame& fr) { VoiceChat v; return run(v, set, fr, 1.0f); };
    auto silent = [](const Out& o) { return o.mic == 0.0f && !o.open && !(o.flags & VoiceFlagTalk); };

    VoiceFrame held = f; held.pushToTalk = true;
    Settings never = s;   never.voiceConsent = 0;
    Settings refused = s; refused.voiceConsent = 2;
    Settings off = s;     off.voiceMode = VoiceMode::Off;
    Settings key = s;     key.voiceMode = VoiceMode::PushToTalk;
    VoiceFrame away = held; away.focused = false;
    VoiceChat cut; cut.ToggleMicCut();
    const bool closed = silent(fresh(never, held)) && silent(fresh(refused, held)) && silent(fresh(off, held)) && silent(fresh(key, f)) && silent(fresh(s, away)) && silent(run(cut, s, held, 1.0f));
    const Out opened = fresh(s, f), keyed = fresh(key, held);
    Check(closed && opened.mic > 8000.0f && opened.open && keyed.mic > 8000.0f && keyed.open, "VOIX : MICRO FERME", "sans accord, refus, coupee, touche lachee, hors fenetre, micro coupe : ferme=%d ; ouvert %.0f, touche %.0f", closed ? 1 : 0, opened.mic, keyed.mic);

    // Consent taken back while speaking: quiet within half a second
    VoiceChat back;
    run(back, s, f, 1.0f);
    const Out after = run(back, off, f, 0.5f);

    // A kill opens both microphones, without distance and for 2.5 s, only if both agreed
    VoiceChat k;
    run(k, key, f, 0.2f);
    k.OnKill(1, 0);
    const Out during = run(k, key, f, 1.0f);
    const bool heard = k.KillPartner() == 1 && k.TargetGain(1) > 1.0f;
    const Out later = run(k, key, f, 2.2f);
    Settings noKill = key; noKill.voiceOnKill = false;
    VoiceFrame theyRefuse = f; theyRefuse.flags[1] = VoiceFlagOn;
    VoiceChat a, b, c, d;
    run(a, noKill, f, 0.1f);     a.OnKill(1, 0);
    run(b, key, theyRefuse, 0.1f); b.OnKill(0, 1);
    run(c, key, f, 0.1f);        c.OnKill(1, 2);  // Two others
    run(d, key, f, 0.1f);        d.ToggleMuted(1); d.OnKill(0, 1);
    const bool none = a.KillPartner() < 0 && b.KillPartner() < 0 && c.KillPartner() < 0 && d.KillPartner() < 0;
    Check(silent(after) && during.mic > 8000.0f && heard && later.mic == 0.0f && k.KillPartner() < 0 && none, "VOIX : KILL", "accord repris %.0f, pendant %.0f, apres 2,5 s %.0f, refus respectes=%d", after.mic, during.mic, later.mic, none ? 1 : 0);

    VoiceChat p;
    p.Update(s, f, kStep);
    const float close = p.TargetGain(2), quiet = p.TargetGain(1);
    f.distance[2] = 95.0f;
    p.Update(s, f, kStep);
    Check(close > 0.99f && quiet == 0.0f && p.TargetGain(2) == 0.0f && VoiceDistanceGain(50.0f) > 0.4f && VoiceDistanceGain(50.0f) < 0.7f, "VOIX : DISTANCE", "10 m %.2f, 50 m %.2f, 95 m %.2f", close, VoiceDistanceGain(50.0f), p.TargetGain(2));
}

// Random starts: places really differ from one match to the next, and every car drives away from its own
void TestSpawns() {
    for (const DmCity city : { DmCity::Neon, DmCity::Miami, DmCity::HongKong }) {
    CityArena a;
    a.BuildCPUOnly(2077u, city);
    Settings set;
    set.dmBotCount = 10;
    int stuck = 0, total = 0, close = 0;
    std::vector<Vector3> mine;
    Vector3 firstBad{};
    for (uint32_t m = 1; m <= 20; ++m) {
        set.dmMatchSeed = m * 7919u;
        DeathmatchWorld dm;
        dm.SetupMatch(a, set, true);
        std::vector<Vector3> from;
        for (const auto& c : dm.GetCars()) from.push_back(c.pos);
        for (size_t i = 0; i < from.size(); ++i) for (size_t j = i + 1; j < from.size(); ++j) if (Vector3Distance(from[i], from[j]) < 60.0f) ++close;
        bool fresh = true;
        for (const auto& p : mine) fresh = fresh && Vector3Distance(p, from[0]) > 1.0f;
        if (fresh) mine.push_back(from[0]);
        std::vector<float> gone(from.size(), 0.0f);
        for (int i = 0; i < 600; ++i) {
            dm.Step(kDt, a, ControlInput{}, set);
            for (size_t k = 0; k < from.size(); ++k) gone[k] = std::max(gone[k], dm.GetCars()[k].alive ? Vector3Distance(dm.GetCars()[k].pos, from[k]) : 999.0f);
        }
        for (size_t k = 0; k < from.size(); ++k) { ++total; if (gone[k] < 12.0f && ++stuck == 1) firstBad = from[k]; }
    }
    Check(stuck * 100 <= total && close == 0 && mine.size() >= 15, "DEPARTS", "%s : %d departs differents sur 20, trop proches=%d, immobiles=%d/%d (premier: %.0f %.1f %.0f)",
          DmCityLabel(city), static_cast<int>(mine.size()), close, stuck, total, firstBad.x, firstBad.y, firstBad.z);
    }
}

void TestRules(Rig& r) {
    // Civilian crushed at speed: +15 pts, +10 HP
    r.Reset();
    DmTrafficUnit u = r.dm.GetTraffic()[0];
    for (const auto& t : r.dm.GetTraffic()) { // One with nobody around: exactly one hit is expected
        bool alone = !t.isDrone;
        for (const auto& o : r.dm.GetTraffic()) alone = alone && (o.id == t.id || Vector3Distance(o.pos, t.pos) > 15.0f);
        for (int i = 1; i < 6; ++i) alone = alone && Vector3Distance(r.Car(i).pos, t.pos) > 15.0f;
        if (alone) { u = t; break; }
    }
    r.Place(0, u.pos, u.yaw);
    r.Car(0).forwardSpeed = 45.0f;
    r.Car(0).hp = 80.0f;
    r.dm.Step(kDt, r.arena, ControlInput{}, r.set);
    Check(r.Car(0).score == kDM.trafficKillPts && std::fabs(r.Car(0).hp - 90.0f) < 0.6f && r.Car(0).trafficKills == 1,
          "TRAFIC CIVIL", "score=+%d PV=%.0f->%.0f", r.Car(0).score, 80.0f, r.Car(0).hp);

    // Assist, revenge, bounty, respawn distance and protection
    r.Reset();
    r.Car(1).hp = r.Car(1).maxHp = 100.0f;
    r.dm.ApplyDamageToCar(r.Car(1), 30.0f, 2, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
    r.dm.ApplyDamageToCar(r.Car(1), 90.0f, 0, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
    const bool assistOk = r.Car(0).score == 100 && r.Car(2).score == 40 && r.Car(2).assists == 1;
    r.Run(kDM.killcamDuration + 3.2f);
    float minD = 1e9f;
    for (int i = 0; i < 6; ++i) if (i != 1) minD = std::min(minD, Vector3Distance(r.Car(i).pos, r.Car(1).pos));
    const bool respawnOk = r.Car(1).alive && minD > kDM.minRespawnDist && r.Car(1).invulnTimer > 0.0f;
    r.dm.ApplyDamageToCar(r.Car(1), 50.0f, 0, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
    const bool invulnOk = r.Car(1).hp >= r.Car(1).maxHp;
    r.Run(8.0f);
    r.Car(0).invulnTimer = 0.0f;
    r.dm.ApplyDamageToCar(r.Car(0), 999.0f, 1, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
    const bool revengeOk = r.Car(1).score == 150;
    Check(assistOk && respawnOk && invulnOk && revengeOk, "SCORE", "assist=%d respawn=%d (%.0f m) protection=%d vengeance=%d",
          assistOk ? 1 : 0, respawnOk ? 1 : 0, minD, invulnOk ? 1 : 0, revengeOk ? 1 : 0);

    r.Reset();
    for (int k = 1; k <= 3; ++k) {
        r.Car(k).invulnTimer = 0.0f;
        r.dm.ApplyDamageToCar(r.Car(k), 999.0f, 0, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
    }
    const bool mw = r.dm.GetMostWantedId() == 0 && r.dm.IsHighIntensityMusic();
    r.Car(0).invulnTimer = 0.0f;
    r.dm.ApplyDamageToCar(r.Car(0), 999.0f, 4, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
    Check(mw && r.Car(4).score == kDM.ptsMostWanted, "MOST WANTED", "prime active=%d, points du chasseur=%d", mw ? 1 : 0, r.Car(4).score);

    // City events: every kind once before any comes back, whatever the draw
    r.Reset();
    bool seen[5] = {};
    for (int i = 0; i < static_cast<int>((kDM.cityEventFirst + 4.0f * kDM.cityEventInterval + 1.0f) / kDt); ++i) {
        r.dm.Step(kDt, r.arena, ControlInput{}, r.set);
        seen[0] = seen[0] || r.dm.IsBlackoutActive();   seen[1] = seen[1] || r.dm.IsOrbitalDropActive();
        seen[2] = seen[2] || r.dm.GetCarrier();         seen[3] = seen[3] || r.dm.IsQuakeOn();
        seen[4] = seen[4] || r.dm.GetOverdrive() > 0.0f;
    }
    r.Reset();
    r.dm.StartEventForTest(DmCityEvent::OrbitalDrop, r.arena);
    const bool drop = r.dm.IsOrbitalDropActive();
    if (drop) r.Place(3, r.dm.GetOrbitalDropPos(), 0.0f);
    r.Run(0.05f);
    Check(seen[0] && seen[1] && seen[2] && seen[3] && seen[4] && drop && r.Car(3).secondaryWeapon == DmWeaponKind::SuperOrbital, "EVENEMENTS", "blackout=%d largage=%d porteur=%d seisme=%d nitro=%d, super-arme prise=%d",
          seen[0], seen[1], seen[2], seen[3], seen[4], r.Car(3).secondaryWeapon == DmWeaponKind::SuperOrbital ? 1 : 0);

    // Overtime: tie at the end of the clock, next kill by a tied player wins
    r.Reset();
    Settings st = r.set;
    st.dmTimeLimitSec = 1;
    r.dm.SetupMatch(r.arena, st, false);
    for (auto& c : r.dm.GetCarsMutable()) { c.isPlayer = true; c.score = 0; }
    r.Car(2).score = r.Car(3).score = 500;
    r.Run(1.1f);
    const bool ot = r.dm.IsOvertime() && !r.dm.IsMatchOver();
    r.Car(0).invulnTimer = r.Car(4).invulnTimer = 0.0f;
    r.dm.ApplyDamageToCar(r.Car(4), 999.0f, 0, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 }); // Not tied: match goes on
    const bool goesOn = !r.dm.IsMatchOver();
    r.dm.ApplyDamageToCar(r.Car(0), 999.0f, 3, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
    Check(ot && goesOn && r.dm.IsMatchOver() && r.Car(3).rank == 1, "MORT SUBITE", "prolongation=%d continue=%d vainqueur=rang %d",
          ot ? 1 : 0, goesOn ? 1 : 0, r.Car(3).rank);
}

// No part of a falling building may ever rise
// Rules of the seventh trial version: slam, side of the fall, weapons of the pads, events, drift
void TestNewRules(Rig& r) {
    // A car pushed into a wall by another one: hurt for real, killed when weak, credited to the pusher
    float lost[3] = {};
    bool credit = false;
    for (int pass = 0; pass < 3; ++pass) { // 0 = alone, 1 = pushed, 2 = pushed and already damaged
        r.Reset();
        r.Place(1, { 531.0f, 0.0f, 60.0f }, 0.0f);
        r.Car(1).archetype = DmArchetype::ArmoredMuscle;
        r.Car(1).hp = r.Car(1).maxHp = 150.0f;
        if (pass == 2) r.Car(1).hp = 30.0f;
        if (pass > 0) r.dm.SlamForTest(1, 0);
        r.Car(1).impulse = { 40.0f, 0.0f, 0.0f };
        for (int i = 0; i < 150 && r.Car(1).alive; ++i) r.dm.UpdateCarForTest(1, ControlInput{}, r.arena, kDt);
        lost[pass] = (pass == 2 ? 30.0f : 150.0f) - r.Car(1).hp;
        if (pass == 2) credit = !r.Car(1).alive && r.Car(0).kills == 1 && r.Car(0).score == kDM.ptsRamKill && !r.dm.GetKillfeed().empty() && r.dm.GetKillfeed()[0].weapon == "PLAQUAGE MORTEL";
    }
    Check(lost[0] < 15.0f && lost[1] > 35.0f && lost[1] <= kDM.slamMaxDmg + 0.1f && credit, "PLAQUAGE", "contre un mur : seul -%.0f PV, pousse -%.0f PV, mortel et compte au pousseur=%d", lost[0], lost[1], credit ? 1 : 0);

    // The whole move, driven: ramming a car stopped in front of a wall
    r.Reset();
    r.Place(1, { 531.0f, 0.0f, 60.0f }, 0.0f);
    r.Place(0, { 505.0f, 0.0f, 60.0f }, PI * 0.5f);
    r.Car(0).forwardSpeed = 45.0f;
    r.Car(1).hp = r.Car(1).maxHp = 150.0f;
    ControlInput full{}; full.throttle = 1.0f;
    for (int i = 0; i < 180 && r.Car(1).alive; ++i) {
        r.dm.UpdateCarForTest(0, full, r.arena, kDt);
        r.dm.UpdateCarForTest(1, ControlInput{}, r.arena, kDt);
        r.dm.UpdatePairsForTest(r.arena, kDt);
    }
    const float crushed = 150.0f - r.Car(1).hp;
    Check(crushed > 60.0f, "PLAQUAGE CONDUIT", "percutee a 45 m/s devant un mur : -%.0f PV, x=%.0f", crushed, r.Car(1).pos.x);

    // Side of the fall: a rocket throws the building over, the cannon brings it down on the shooter
    float side[2] = {};
    for (int pass = 0; pass < 2; ++pass) {
        r.Reset();
        const int bi = FindBuilding(r.arena, false);
        const CityBuilding b0 = r.arena.GetBuildings()[static_cast<size_t>(bi)];
        r.Place(0, { b0.center.x - b0.halfW - 9.0f, b0.center.y, b0.center.z }, PI * 0.5f);
        r.Car(0).secondaryWeapon = DmWeaponKind::Rockets; r.Car(0).secondaryAmmo = 4;
        ControlInput in{}; in.firePrimary = pass == 1;
        for (int i = 0; i < 120 * 6; ++i) {
            if (pass == 0 && i % 90 == 0) { r.Car(0).secondaryCd = 0.0f; r.dm.FireSecondary(r.Car(0), r.arena, false); }
            r.dm.Step(kDt, r.arena, in, r.set);
            if (r.arena.GetBuildings()[static_cast<size_t>(bi)].collapseTold) break;
        }
        side[pass] = r.arena.GetBuildings()[static_cast<size_t>(bi)].fallDir.x; // The shooter is on the -X side
    }
    Check(side[0] > 0.7f && side[1] < -0.7f, "SENS DE LA CHUTE", "roquette : %.2f (de l'autre cote), Gatling : %.2f (vers le tireur)", side[0], side[1]);

    // Weapon pads: what is shown is what is given, then another draw. A wreck leaves its weapon
    int wrong = 0, kinds = 0;
    r.Reset();
    for (const auto& pd : r.arena.GetPads()) if (pd.kind == CityPadKind::Weapon) kinds |= 1 << static_cast<int>(pd.weapon);
    for (int k = 0; k < 12; ++k) {
        const CityPad pd = r.arena.GetPads()[static_cast<size_t>(k)];
        r.Car(0).secondaryWeapon = DmWeaponKind::None; r.Car(0).secondaryAmmo = 0; r.Car(0).pos = pd.pos; r.Car(0).groundY = pd.pos.y;
        r.dm.Step(kDt, r.arena, ControlInput{}, r.set);
        if (r.Car(0).secondaryWeapon != pd.weapon || r.Car(0).secondaryAmmo <= 0 || r.arena.GetPads()[static_cast<size_t>(k)].cooldown <= 0.0f) ++wrong;
    }
    r.Reset();
    r.Place(2, { -60.0f, 0.0f, -100.0f }, 0.0f);
    r.Car(2).secondaryWeapon = DmWeaponKind::HomingMissiles; r.Car(2).secondaryAmmo = 1;
    r.dm.ApplyDamageToCar(r.Car(2), 999.0f, 0, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
    int left = 0;
    for (const auto& o : r.dm.GetWreckOrbs()) if (o.weapon == DmWeaponKind::HomingMissiles && o.ammo == 1) ++left;
    r.Run(2.0f);
    r.Place(3, { -60.0f, 0.0f, -100.0f }, 0.0f); r.Car(3).secondaryWeapon = DmWeaponKind::Mines; r.Car(3).secondaryAmmo = 2;
    r.Run(0.05f);
    const bool keeps = r.Car(3).secondaryWeapon == DmWeaponKind::Mines;
    r.Place(4, { -60.0f, 0.0f, -100.0f }, 0.0f);
    r.Run(0.05f);
    const bool taken = r.Car(4).secondaryWeapon == DmWeaponKind::HomingMissiles && r.Car(4).secondaryAmmo == 1;
    Check(wrong == 0 && (kinds & (kinds - 1)) != 0 && left == 1 && keeps && taken, "ARMES VISIBLES", "12 bornes, differences=%d, arme lachee=%d, on garde la sienne=%d, mains vides la prend=%d", wrong, left, keeps, taken);

    // Convoy: three vehicles in a row on the streets, solid, and the super weapon where it dies
    r.Reset();
    r.dm.StartEventForTest(DmCityEvent::Convoy, r.arena);
    float gapLo = 1e9f, gapHi = 0.0f, far = 0.0f;
    int inWall = 0;
    const Vector3 c0 = r.dm.GetConvoyTruck() ? r.dm.GetConvoyTruck()->pos : Vector3{};
    for (int i = 0; i < 120 * 30 && r.dm.GetConvoyTruck(); ++i) {
        r.dm.Step(kDt, r.arena, ControlInput{}, r.set);
        Vector3 at[4] = {};
        for (const auto& u : r.dm.GetTraffic()) if (u.convoy) at[u.convoy] = u.pos;
        for (int k = 1; k < 3; ++k) { const float g = Vector3Distance(at[k], at[k + 1]); gapLo = std::min(gapLo, g); gapHi = std::max(gapHi, g); }
        far = std::max(far, Vector3Distance(c0, at[2]));
        for (const auto& b : r.arena.GetBuildings()) if (b.state == CityBuildingState::Intact && b.DistanceTo(at[2].x, at[2].z) < 0.5f) ++inWall;
    }
    const bool running = r.dm.GetConvoyTruck() != nullptr;
    int rounds = 0;
    Vector3 died{};
    r.Car(0).score = 0;
    while (r.dm.GetConvoyTruck() && rounds < 20) { died = r.dm.GetConvoyTruck()->pos; r.dm.SplashForTest(died, 5.0f, 0.0f, 0.5f * kDM.rocketBldgDmg, 0, r.arena); ++rounds; }
    const bool loot = r.dm.IsOrbitalDropActive() && Vector3Distance(r.dm.GetOrbitalDropPos(), died) < 0.1f;
    Check(running && gapLo > 6.0f && gapHi < 14.0f && far > 80.0f && inWall == 0 && rounds == 3 && loot && r.Car(0).score == kDM.ptsConvoy, "CONVOI", "ecart %.1f a %.1f m, trajet %.0f m, dans un mur=%d, roquettes=%d, super-arme=%d, points=%d", gapLo, gapHi, far, inWall, rounds, loot, r.Car(0).score);
    r.Reset();
    r.dm.StartEventForTest(DmCityEvent::Convoy, r.arena);
    r.Run(kDM.convoyLife + 1.0f);
    const bool gone = !r.dm.GetConvoyTruck();

    // Earthquake: nothing moves during the warning, then the whole district
    r.Reset();
    r.dm.StartEventForTest(DmCityEvent::Quake, r.arena);
    const Vector3 q = r.dm.GetQuakePos();
    auto standing = [&]() { int n = 0; for (const auto& b : r.arena.GetBuildings()) if (b.state == CityBuildingState::Intact && std::hypot(b.center.x - q.x, b.center.z - q.z) < kDM.quakeRadius) ++n; return n; };
    const int s0 = standing();
    r.Run(kDM.quakeWarnSec - 0.3f);
    const int s1 = standing();
    r.Run(12.0f);
    const int s2 = standing();
    Check(gone && s0 >= 4 && s1 == s0 && s0 - s2 >= std::min(s0, kDM.quakeBuildings), "SEISME", "immeubles du quartier : %d, pendant l'alerte %d, apres %d ; convoi reparti=%d", s0, s1, s2, gone);

    // Nitro for everybody, then the drift that fills the gauge
    r.Reset();
    r.dm.StartEventForTest(DmCityEvent::Overdrive, r.arena);
    ControlInput boost{}; boost.nitro = true; boost.throttle = 1.0f;
    r.Place(0, { -60.0f, 0.0f, -400.0f }, 0.0f);
    float low = 1.0f;
    for (int i = 0; i < 120 * 5; ++i) { r.dm.Step(kDt, r.arena, boost, r.set); low = std::min(low, r.Car(0).nitro); }
    const bool on = r.dm.GetOverdrive() > 14.0f;
    r.Run(16.0f);
    const bool over = r.dm.GetOverdrive() <= 0.0f;
    float gain[2] = {};
    for (int pass = 0; pass < 2; ++pass) {
        r.Reset();
        r.Place(0, r.arena.ToWorld(0.0f, 0.0f, 0.0f), 0.0f);
        r.Car(0).archetype = DmArchetype::ArmoredMuscle;
        r.Car(0).forwardSpeed = 32.0f; r.Car(0).nitro = 0.1f;
        ControlInput in{}; in.throttle = 1.0f; in.steer = 1.0f; in.handbrake = true;
        for (int i = 0; i < (pass == 0 ? 240 : 40); ++i) { r.dm.UpdateCarForTest(0, in, r.arena, kDt); r.Car(0).pos = r.arena.ToWorld(0.0f, 0.0f, 0.0f); } // On the spot: no wall, no near miss
        gain[pass] = r.Car(0).nitro - 0.1f;
    }
    Check(low > 0.98f && on && over && gain[0] > 0.25f && gain[0] < 0.60f && gain[1] < 0.03f, "NITRO ET DERAPAGE", "nitro illimitee : minimum %.0f %%, finie=%d ; derapage de 2 s : +%.0f %%, de 0.3 s : +%.0f %%", low * 100.0f, over, gain[0] * 100.0f, gain[1] * 100.0f);

    // One rival of each character, the same on every machine
    int count[4] = {};
    for (int i = 1; i < 5; ++i) ++count[static_cast<int>(r.Car(i).temper)];
    Check(count[0] == 1 && count[1] == 1 && count[2] == 1 && count[3] == 1, "CARACTERES", "kamikaze=%d chasseur=%d demolisseur=%d charognard=%d", count[0], count[1], count[2], count[3]);
}

void TestCollapseShape() {
    float worst = 0.0f, worstTop = 0.0f;
    int bad = 0, count = 0;
    for (int city = 0; city < 3; ++city) {
        CityArena a;
        a.BuildCPUOnly(777u, static_cast<DmCity>(city));
        for (const CityBuilding& src : a.GetBuildings()) {
            CityBuilding b = src;
            float rise = 0.0f;
            for (int d = 0; d < 8; ++d) {
                const float an = 0.3f + PI * 0.25f * static_cast<float>(d);
                b.fallDir = { std::sin(an), std::cos(an) };
                for (b.collapseTimer = 0.0f; b.collapseTimer <= kDM.collapseDur; b.collapseTimer += 0.1f) {
                    const int n = b.CollapseSections();
                    for (int s = 0; s < n; ++s) {
                        const Matrix m = b.CollapseMatrix(s);
                        for (int c = 0; c < 8; ++c) {
                            const Vector3 p{ (c & 1) ? b.halfW : -b.halfW, b.height * static_cast<float>(s + ((c >> 2) & 1)) / static_cast<float>(n), (c & 2) ? b.halfD : -b.halfD };
                            const float y = Vector3Transform(p, m).y - b.center.y;
                            rise = std::max(rise, y - p.y);
                            worstTop = std::max(worstTop, y - b.height);
                        }
                    }
                }
            }
            worst = std::max(worst, rise);
            if (rise > 1.0f) ++bad;
            ++count;
        }
    }
    Check(worst < 1.0f, "CHUTE DES IMMEUBLES", "%d immeubles x 8 directions, montee max=%.1f m (sommet %.1f m), immeubles qui montent=%d", count, worst, worstTop, bad);
}

// Cannon on the buildings: time to bring them down, states on the way
void TestFacades() {
    Rig r;
    float sec[3] = {}; int stages[3] = {}, holes = 0;
    for (int kind = 0; kind < 3; ++kind) {
        for (size_t i = 0; i < r.arena.GetBuildings().size(); ++i) {
            CityBuilding& b = r.arena.GetBuildings()[i];
            const int k = b.style == CityStyle::Containers ? 0 : (b.height >= kDM.buildingTallThreshH ? 2 : 1);
            if (k != kind || b.state != CityBuildingState::Intact) continue;
            r.dm.HitBuildingForTest(r.arena, static_cast<int>(i), sec[kind], stages[kind]);
            holes = std::max(holes, static_cast<int>(b.holes.size()));
            break;
        }
    }
    const bool ok = sec[1] > 3.0f && sec[1] < 4.1f && sec[2] > 3.0f && sec[2] < 4.2f && stages[1] == 3 && stages[2] == 3 && holes > 0;
    Check(ok, "FACADES", "Gatling : bas %.1f s, moyen %.1f s, tour %.1f s, etats vus=%d/%d, trous=%d", sec[0], sec[1], sec[2], stages[1], stages[2], holes);
}

// Blade, harpoon, bulldozer, automatic reset, end of the match, sky
void TestAbilities() {
    Rig r;
    auto drive = [&](int id, float sec, bool nitro, float throttle = 1.0f) {
        ControlInput in{};
        in.nitro = nitro; in.throttle = throttle;
        for (int i = 0; i < static_cast<int>(sec / kDt); ++i) {
            for (int k = 0; k < static_cast<int>(r.dm.GetCars().size()); ++k) r.dm.UpdateCarForTest(k, k == id ? in : ControlInput{}, r.arena, kDt);
            r.dm.UpdatePairsForTest(r.arena, kDt);
        }
    };
    auto as = [&](int id, DmArchetype a) { DmCar& c = r.Car(id); c.archetype = a; c.hp = c.maxHp = kDM.archetypes[static_cast<int>(a)].maxHp; c.nitro = 1.0f; c.abilityCd = 0.0f; };

    // Blade: any car from behind, the Juggernaut never by the nose, then 8 s of immunity
    bool flipped[3] = {}; float lost[3] = {};
    for (int k = 0; k < 3; ++k) {
        r.Reset();
        r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f); as(0, DmArchetype::Interceptor);
        r.Place(1, { -60.0f, 0.0f, -130.0f }, k == 2 ? PI : 0.0f); as(1, k == 0 ? DmArchetype::ArmoredMuscle : DmArchetype::Juggernaut);
        r.Car(0).forwardSpeed = 45.0f;
        drive(0, 1.0f, true);
        flipped[k] = r.Car(1).flipTimer > 0.0f;
        lost[k] = r.Car(1).maxHp - r.Car(1).hp;
    }
    Check(flipped[0] && flipped[1] && !flipped[2] && std::fabs(lost[0] - kDM.bladeDmg) < 1.0f, "LAME", "Muscle=%d (-%.0f PV), Juggernaut par derriere=%d, de face=%d", flipped[0], lost[0], flipped[1], flipped[2]);

    // Harpoon: the runaway is caught and pulled back
    float gap[2] = {};
    for (int k = 0; k < 2; ++k) {
        r.Reset();
        r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f); as(0, DmArchetype::ArmoredMuscle);
        r.Place(1, { -60.0f, 0.0f, -140.0f }, 0.0f); as(1, DmArchetype::Interceptor);
        if (k == 0) r.Car(0).abilityCd = 99.0f;
        ControlInput in{}; in.nitro = true; in.throttle = 1.0f;
        r.Car(0).forwardSpeed = r.Car(1).forwardSpeed = 30.0f;
        ControlInput run{}; run.throttle = 1.0f;
        for (int i = 0; i < 180; ++i) { r.dm.UpdateCarForTest(0, i < 6 ? in : run, r.arena, kDt); r.dm.UpdateCarForTest(1, run, r.arena, kDt); r.dm.UpdatePairsForTest(r.arena, kDt); }
        gap[k] = Vector3Distance(r.Car(0).pos, r.Car(1).pos);
    }
    const bool held = r.Car(0).hookTarget == 1;
    for (int i = 0; i < 180; ++i) { r.dm.UpdateCarForTest(0, ControlInput{}, r.arena, kDt); r.dm.UpdateCarForTest(1, ControlInput{}, r.arena, kDt); r.dm.UpdatePairsForTest(r.arena, kDt); }
    Check(held && gap[1] < gap[0] - 10.0f && r.Car(0).hookTarget < 0 && r.Car(1).ccImmune > 5.0f, "HARPON", "ecart apres 1.5 s : %.0f m sans, %.0f m avec, lache ensuite=%d", gap[0], gap[1], r.Car(0).hookTarget < 0);

    // Harpoon again: key pressed before a car comes by, on the side or head-on, with an empty nitro gauge
    int caught = 0;
    for (int k = 0; k < 4; ++k) {
        r.Reset();
        const float x = (k & 1) ? 5.0f : -5.0f;
        r.Place(0, { -60.0f, 0.0f, -170.0f }, 0.0f); as(0, DmArchetype::ArmoredMuscle);
        r.Place(1, { -60.0f + x, 0.0f, k < 2 ? -112.0f : -190.0f }, k < 2 ? PI : 0.0f); as(1, DmArchetype::Interceptor);
        r.Car(0).nitro = 0.0f;
        r.Car(1).forwardSpeed = 45.0f;
        ControlInput tap{}, run{}; tap.nitro = true; run.throttle = 1.0f;
        bool ok = false;
        for (int i = 0; i < 150; ++i) { r.dm.UpdateCarForTest(0, i < 3 ? tap : ControlInput{}, r.arena, kDt); r.dm.UpdateCarForTest(1, run, r.arena, kDt); r.dm.UpdatePairsForTest(r.arena, kDt); ok = ok || r.Car(0).hookTarget == 1; }
        caught += ok;
    }
    Check(caught == 4, "HARPON AU PASSAGE", "%d voitures accrochees sur 4 (deux de face, deux qui doublent, jauge de nitro vide)", caught);

    // Bulldozer: goes through a building, not through a tower
    bool crossed[2] = {}, felled[2] = {};
    for (int k = 0; k < 2; ++k) {
        for (const auto& b : r.arena.GetBuildings()) {
            if ((b.height >= kDM.buildingTallThreshH) != (k == 1) || b.state != CityBuildingState::Intact) continue;
            const float back = b.halfD + 34.0f;
            const Vector3 from = b.PointToWorld(0.0f, 0.0f, back), to = b.PointToWorld(0.0f, 0.0f, 0.0f);
            float hd = 0.0f; int hb = -1;
            if (!r.arena.RaycastLOS({ from.x, from.y + 1.0f, from.z }, { to.x, to.y + 1.0f, to.z }, hd, hb) || hb != b.id || !r.arena.InsideArena(from, 30.0f) || r.arena.SampleGroundAndWalls(from, 3.0f, from.y).hitWall) continue;
            const int id = b.id;
            const Vector2 center{ b.center.x, b.center.z };
            const float half = b.halfD;
            r.Reset();
            r.Place(0, from, std::atan2(to.x - from.x, to.z - from.z)); as(0, DmArchetype::Juggernaut);
            r.Car(0).forwardSpeed = 32.0f;
            const Vector3 f = r.Car(0).GetForward();
            drive(0, 2.4f, true);
            crossed[k] = (r.Car(0).pos.x - center.x) * f.x + (r.Car(0).pos.z - center.y) * f.z > half * 0.5f;
            felled[k]  = r.arena.GetBuildings()[static_cast<size_t>(id)].state != CityBuildingState::Intact;
            break;
        }
    }
    Check(crossed[0] && felled[0] && !crossed[1] && !felled[1], "BULLDOZER", "immeuble traverse=%d abattu=%d, tour traversee=%d abattue=%d", crossed[0], felled[0], crossed[1], felled[1]);

    // Once the match is over the world goes on, but no longer counts
    r.Reset();
    Settings st = r.set;
    st.dmTimeLimitSec = 1;
    r.dm.SetupMatch(r.arena, st, false);
    r.Car(2).score = 700;
    r.Run(1.2f);
    const bool over = r.dm.IsMatchOver();
    const Vector3 p0 = r.Car(3).pos;
    int score0 = 0, score1 = 0;
    for (const auto& c : r.dm.GetCars()) score0 += c.score;
    r.Run(2.0f);
    for (const auto& c : r.dm.GetCars()) score1 += c.score;
    Check(over && Vector3Distance(p0, r.Car(3).pos) > 2.0f && score0 == score1, "FIN DE PARTIE", "fini=%d, un bot roule encore %.0f m, scores figes=%d", over, Vector3Distance(p0, r.Car(3).pos), score0 == score1);

    // The dynamic sky and the blackout never jump
    Settings dyn = TestSettings();
    dyn.dmAmbiance = DmAmbiance::Dynamic;
    r.dm.SetupMatch(r.arena, dyn, false);
    float jump = 0.0f, lo = 1.0f, hi = 0.0f, wet = 0.0f;
    r.dm.SetSkyForTest(0.0f, 0.0f);
    DmSky last = r.dm.GetSky();
    for (float t = 0.0f; t < 700.0f; t += 0.1f) {
        r.dm.SetSkyForTest(t, 0.0f);
        const DmSky s = r.dm.GetSky();
        jump = std::max({ jump, std::fabs(s.day - last.day), std::fabs(s.dusk - last.dusk), std::fabs(s.night - last.night), std::fabs(s.rain - last.rain) });
        lo = std::min(lo, s.day); hi = std::max(hi, s.day); wet = std::max(wet, s.rain);
        last = s;
    }
    Check(jump < 0.03f && lo < 0.05f && hi > 0.95f && wet > 0.9f, "CIEL DYNAMIQUE", "plus grand saut en 0.1 s=%.3f, jour %.2f a %.2f, pluie max %.2f", jump, lo, hi, wet);
}

// Switch: the places are exchanged and nothing else, the missile hits the other car, its death counts for the one who asked.
// Then the same thing between a host and a client, along with a missile sent back by the client
void TestSwitch(Rig& r) {
    r.Reset(); r.dm.ClearTrafficForTest();
    for (auto& c : r.dm.GetCarsMutable()) if (c.id > 2) { c.alive = false; c.respawnTimer = 99.0f; }
    r.Place(0, { -60.0f, 0.0f, -80.0f }, 0.0f);
    r.Place(1, { 180.0f, 0.0f, 100.0f }, 1.0f);
    r.Place(2, { -60.0f, 0.0f, -170.0f }, 0.0f);
    r.Car(1).hp = 60.0f;
    r.Car(2).secondaryWeapon = DmWeaponKind::HomingMissiles; r.Car(2).secondaryAmmo = 1; r.Car(2).missileLockId = 0; r.Car(2).missileLockProg = 1.0f;
    r.dm.FireSecondary(r.Car(2), r.arena, false);
    r.Car(2).invulnTimer = 30.0f; // Protected: never chosen
    r.Run(0.3f);
    const Vector3 p0 = r.Car(0).pos, p1 = r.Car(1).pos;
    const float   h0 = r.Car(0).hp;
    r.Car(0).secondaryWeapon = DmWeaponKind::Switch; r.Car(0).secondaryAmmo = 1;
    r.dm.FireSecondary(r.Car(0), r.arena, false);
    r.Run(0.02f);
    const bool moved = Vector3Distance(r.Car(0).pos, p1) < 2.0f && Vector3Distance(r.Car(1).pos, p0) < 2.0f && r.Car(0).hp == h0 && r.Car(1).hp == 60.0f && r.Car(0).secondaryAmmo == 0;
    r.Run(2.5f);
    const std::string feed = r.dm.GetKillfeed().empty() ? "" : r.dm.GetKillfeed().back().weapon;
    const bool credited = !r.Car(1).alive && r.Car(0).kills == 1 && r.Car(2).kills == 0 && r.Car(0).hp == h0;
    r.Reset();
    for (auto& c : r.dm.GetCarsMutable()) if (c.id > 0) c.invulnTimer = 30.0f;
    r.Car(0).secondaryWeapon = DmWeaponKind::Switch; r.Car(0).secondaryAmmo = 1;
    r.dm.FireSecondary(r.Car(0), r.arena, false);
    const bool kept = r.Car(0).secondaryWeapon == DmWeaponKind::Switch && r.Car(0).secondaryAmmo == 1;
    Check(moved && credited && feed == "SWITCH" && kept, "SWITCH", "places echangees, PV gardes=%d, le missile tue l'autre et compte pour moi=%d (%s), personne de libre : garde=%d", moved, credited, feed.c_str(), kept);
}

// First city whose street at (-60, -170) is long, open and almost straight: what the online duels below need
uint32_t OpenStreetSeed(DmCity city) {
    static uint32_t found = 0u;
    for (uint32_t seed = 777u; found == 0u && seed < 1777u; ++seed) {
        CityArena a;
        a.BuildCPUOnly(seed, city);
        const Vector3 o = a.ToWorld(-60.0f, -170.0f), far = a.ToWorld(-60.0f, -70.0f);
        bool ok = true;
        auto free = [&](float x, float z) {
            const float y = a.TerrainY(x, z);
            const Vector2 p = a.ToPlan(x, z);
            const CityArenaSample s = a.SampleGroundAndWalls({ x, y, z }, kDM.carRadius, y);
            return !s.hitWall && !s.inWater && std::fabs(s.groundY - y) < 0.3f && a.SurfaceAt(p.x, p.y) == CityArena::Surface::Asphalt;
        };
        for (float d = -5.0f; ok && d <= 75.0f; d += 1.0f) ok = free(o.x, o.z + d) && std::fabs(a.TerrainY(o.x, o.z + d) - o.y) < 2.0f;
        for (float d = -155.0f; ok && d <= -145.0f; d += 1.0f) ok = free(o.x, o.z + d);
        for (float t = 0.0f; ok && t <= 1.0f; t += 0.01f) ok = free(o.x + (far.x - o.x) * t, o.z + (far.z - o.z) * t);
        if (ok) found = seed;
    }
    return found == 0u ? 777u : found;
}

void TestSwitchOnline() {
    const uint32_t openSeed = OpenStreetSeed(DmCity::HongKong);
    CityArena ha, ca;
    ha.BuildCPUOnly(openSeed, DmCity::HongKong);
    ca.BuildCPUOnly(openSeed, DmCity::HongKong);
    Settings set = TestSettings(6);
    set.dmCitySeed = openSeed;
    std::vector<NetLobbyPlayer> lp(2);
    lp[1].look = MakeLook(77, false, 2, 13, 8, 7, 13, 11);
    for (int i = 0; i < 2; ++i) { auto& l = lp[static_cast<size_t>(i)]; l.slot = i; l.connected = true; l.isHost = i == 0; std::snprintf(l.name, sizeof(l.name), i == 0 ? "HOTE" : "CLIENT"); }
    DeathmatchWorld host, client;
    host.SetupMultiplayerMatch(ha, set, 0, lp, true);
    client.SetupMultiplayerMatch(ca, set, 1, lp, false);
    int tick = 0;
    auto run = [&](int steps) {
        std::vector<NetDmEventPacket> evs; std::vector<NetDmFirePacket> up, down;
        for (int i = 0; i < steps; ++i, ++tick) {
            host.Step(kDt, ha, ControlInput{}, set); client.Step(kDt, ca, ControlInput{}, set);
            evs.clear(); up.clear(); down.clear();
            client.ConsumeOutgoingDmFires(up);
            for (const auto& f : up) host.ApplyRemoteDmFire(f, ha);
            host.ConsumeOutgoingDmFires(down); host.ConsumeOutgoingDmEvents(evs);
            for (const auto& f : down) client.ApplyRemoteDmFire(f, ca);
            for (const auto& e : evs) client.ApplyHostDmEvent(e, ca);
            if (tick % 4 != 0) continue;
            host.ApplyRemoteCarPacket(client.BuildCarPacket(1));
            for (int c = 0; c < static_cast<int>(host.GetCars().size()); ++c) if (c != 1) client.ApplyRemoteCarPacket(host.BuildCarPacket(c));
        }
    };
    run(120);
    int good = 0; float worst = 0.0f;
    const int tries = 6;
    for (int k = 0; k < tries; ++k) {
        for (DeathmatchWorld* w : { &host, &client }) for (auto& c : w->GetCarsMutable()) c.invulnTimer = 0.0f;
        const int user = k & 1; // The host, then the client
        for (DeathmatchWorld* w : { &host, &client }) { DmCar& c = w->GetCarsMutable()[static_cast<size_t>(user)]; c.secondaryWeapon = DmWeaponKind::Switch; c.secondaryAmmo = 1; c.secondaryCd = 0.0f; }
        std::vector<Vector3> was;
        for (const auto& c : host.GetCars()) was.push_back(c.pos);
        DeathmatchWorld& w = user ? client : host;
        w.FireSecondary(w.GetCarsMutable()[static_cast<size_t>(user)], user ? ca : ha, true);
        run(6);
        float err = 0.0f;
        for (size_t i = 0; i < was.size(); ++i) if (host.GetCars()[i].alive && client.GetCars()[i].alive) err = std::max(err, Vector3Distance(host.GetCars()[i].pos, client.GetCars()[i].pos));
        worst = std::max(worst, err);
        int swapped = -1;
        for (size_t i = 0; i < was.size(); ++i) if (static_cast<int>(i) != user && Vector3Distance(host.GetCars()[i].pos, was[static_cast<size_t>(user)]) < 9.0f && Vector3Distance(host.GetCars()[static_cast<size_t>(user)].pos, was[i]) < 9.0f) swapped = static_cast<int>(i);
        if (swapped >= 0 && err < 8.0f) ++good;
        run(150);
    }
    // Horn of the client: heard once by the host, with the right sound, and nothing for a second press too early
    for (DeathmatchWorld* w : { &host, &client }) { DmCar& c = w->GetCarsMutable()[1]; w->PlaceForTest(1, Vector3Add(w->GetCars()[0].pos, { 8.0f, 0.0f, 0.0f }), 0.0f); c.alive = true; c.hp = c.maxHp; }
    run(12); // The new place of the client reaches the host
    host.AudioEvents().Clear(); client.AudioEvents().Clear();
    client.Honk(client.GetPlayerMutable()); run(2);
    const DmSoundAt &hh = host.AudioEvents().horn, &hc = client.AudioEvents().horn;
    const bool heard = hh.count == 1 && hh.what[0] == HornCode(lp[1].look) && Vector3Distance(hh.at[0], host.GetPlayer().pos) < 30.0f && hc.count == 1 && hc.what[0] == HornCode(lp[1].look);
    host.AudioEvents().Clear();
    client.Honk(client.GetPlayerMutable()); run(2);
    const bool calm = host.AudioEvents().horn.count == 0;
    // Its kill effect: the three rings of the supernova on both machines, counted for the client only
    for (DeathmatchWorld* w : { &host, &client }) w->GetCarsMutable()[2].invulnTimer = 0.0f;
    for (DeathmatchWorld* w : { &host, &client }) { DmCar& c = w->GetCarsMutable()[2]; c.alive = true; c.hp = c.maxHp; c.potatoTimer = c.swapTimer = 0.0f; c.swapBy = -1; } // Not one of the cars just exchanged: its loss would go to the switch
    host.ApplyDamageToCar(host.GetCarsMutable()[2], 9999.0f, 1, DmWeaponKind::Rockets, ha, { 0, 0, 1 }); run(1);
    int rings[2] = {};
    for (int i = 0; i < 2; ++i) for (const auto& s : (i ? client : host).GetShockwaves()) rings[i] += std::fabs(s.maxRadius - 34.0f) < 0.1f;
    const bool sameLook = host.GetCars()[1].look == lp[1].look && client.GetCars()[1].look == lp[1].look;
    Check(heard && calm && rings[0] == 1 && rings[1] == 1 && sameLook && client.GetLocalKillsWith(DmWeaponKind::Rockets) == 1 && host.GetLocalKillsWith(DmWeaponKind::Rockets) == 0, "KLAXON ET EFFET EN LIGNE",
          "klaxon entendu=%d, sans repetition=%d, effet de kill hote=%d client=%d, meme voiture=%d, kill compte=%d", heard, calm, rings[0], rings[1], sameLook, client.GetLocalKillsWith(DmWeaponKind::Rockets));
    // The client sends a missile of the host back: same decision on both sides
    auto put = [&](int id, Vector3 p) { for (DeathmatchWorld* w : { &host, &client }) { DmCar& c = w->GetCarsMutable()[static_cast<size_t>(id)]; w->PlaceForTest(id, p, 0.0f); c.alive = true; c.hp = c.maxHp; c.invulnTimer = 0.0f; c.flaresCooldown = 0.0f; c.netHasTarget = false; } };
    host.ClearTrafficForTest(); client.ClearTrafficForTest();
    for (DeathmatchWorld* w : { &host, &client }) for (auto& c : w->GetCarsMutable()) if (c.id > 1) { c.alive = false; c.respawnTimer = 99.0f; }
    put(0, ha.ToWorld(-60.0f, -170.0f)); put(1, ha.ToWorld(-60.0f, -70.0f));
    run(30);
    DmCar& h = host.GetPlayerMutable();
    h.secondaryWeapon = DmWeaponKind::HomingMissiles; h.secondaryAmmo = 1; h.secondaryCd = 0.0f; h.missileLockId = 1; h.missileLockProg = 1.0f;
    host.FireSecondary(h, ha, true);
    DmCar& mine = client.GetPlayerMutable();
    bool pressed = false;
    int  sent = 0;
    for (int i = 0; i < 360; ++i) {
        run(1);
        if (!pressed && mine.missileWarning && mine.missileEta < 0.4f) { pressed = true; client.DeployFlares(mine, true); run(2); for (DeathmatchWorld* w : { &host, &client }) for (const auto& pr : w->GetProjectiles()) if (pr.active && pr.ownerId == 1 && pr.targetCarId == 0) ++sent; }
    }
    Check(good == tries && sent == 2 && mine.hp == mine.maxHp && h.hp < h.maxHp, "SWITCH EN LIGNE", "echanges identiques des deux cotes : %d/%d (ecart max %.1f m) ; missile renvoye par le client=%d, PV hote -%.0f, client -%.0f", good, tries, worst, sent == 2, h.maxHp - h.hp, mine.maxHp - mine.hp);
}

void TestAiMatches(bool quick) {
    const uint32_t seeds[3] = { 2077u, 7u, 54321u };
    for (int m = 0; m < (quick ? 1 : 3); ++m) {
        CityArena arena;
        arena.BuildCPUOnly(seeds[m], static_cast<DmCity>(m));
        Settings set = TestSettings(m == 1 ? 12 : 10);
        set.dmCitySeed = seeds[m];
        set.dmFormat = DmWinFormat::TimeOnly;
        set.dmTimeLimitSec = 180;
        DeathmatchWorld dm;
        dm.SetupMatch(arena, set, true); // Attract mode: the AI drives everybody
        double speed = 0.0, stuck = 0.0, n = 0.0;
        long inside = 0;
        int nan = 0, ring = 0, tunnel = 0;
        size_t maxPart = 0;
        double worst = 0.0;
        int slams = 0, was = 0;
        const auto t0 = std::chrono::steady_clock::now();
        int steps = 0;
        for (; steps < 120 * 260 && !dm.IsMatchOver(); ++steps) {
            const auto s0 = std::chrono::steady_clock::now();
            dm.Step(kDt, arena, ControlInput{}, set);
            worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0).count());
            dm.AudioEvents().Clear();
            { int all = 0; for (const auto& c : dm.GetCars()) all += c.kills; if (all > was && !dm.GetKillfeed().empty() && dm.GetKillfeed()[0].weapon == "PLAQUAGE MORTEL") ++slams; was = all; }
            maxPart = std::max(maxPart, dm.GetParticles().size());
            if (steps % 12 != 0) continue;
            for (const auto& c : dm.GetCars()) {
                if (!std::isfinite(c.pos.x) || !std::isfinite(c.pos.y) || !std::isfinite(c.pos.z) || !std::isfinite(c.forwardSpeed)) ++nan;
                if (!c.alive) continue;
                n += 1.0;
                speed += std::fabs(c.forwardSpeed);
                if (std::fabs(c.forwardSpeed) < 2.0f) stuck += 1.0;
                const float ry = arena.RelativeY(c.pos);
                if (ry > 9.0f) ++ring;
                if (ry < -5.0f) ++tunnel;
                if (!arena.InsideArena(c.pos, -2.0f) || ry < -9.0f) ++inside;
            }
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / std::max(1, steps);
        int kills = 0, down = 0;
        for (const auto& c : dm.GetCars()) kills += c.kills;
        for (const auto& b : arena.GetBuildings()) if (b.state != CityBuildingState::Intact) ++down;
        int tk[4] = {}, td[4] = {};
        for (const auto& c : dm.GetCars()) { tk[static_cast<int>(c.temper)] += c.kills; td[static_cast<int>(c.temper)] += c.deaths; }
        TraceLog(LOG_INFO, "[DEATHMATCH-TEST] caracteres (kills/morts) : kamikaze %d/%d, chasseur %d/%d, demolisseur %d/%d, charognard %d/%d ; plaquages mortels=%d, pas le plus long=%.1f ms, particules max=%d", tk[0], td[0], tk[1], td[1], tk[2], td[2], tk[3], td[3], slams, worst, static_cast<int>(maxPart));
        speed /= std::max(1.0, n);
        stuck /= std::max(1.0, n);
        Check(nan == 0 && inside == 0 && dm.IsMatchOver() && kills >= 10 && speed > 20.0 && stuck < 0.12, "PARTIE IA",
              "%s seed=%u voitures=%d kills=%d immeubles=%d vitesse moy=%.0f m/s immobiles=%.1f%% rocade=%.1f%% tunnel=%.1f%% hors-carte=%ld pas=%.3f ms",
              DmCityLabel(static_cast<DmCity>(m)), seeds[m], static_cast<int>(dm.GetCars().size()), kills, down, speed, stuck * 100.0,
              100.0 * ring / std::max(1.0, n), 100.0 * tunnel / std::max(1.0, n), inside, ms);
    }
}

// Host and client worlds exchanging their packets in memory, with latency-free delivery
void TestHostClient() {
    CityArena ha, ca;
    ha.BuildCPUOnly(777u, DmCity::HongKong);
    ca.BuildCPUOnly(777u, DmCity::HongKong);
    Settings set = TestSettings(6);
    set.dmCitySeed = 777u;
    set.dmFormat = DmWinFormat::TimeOnly;
    std::vector<NetLobbyPlayer> lp(2);
    for (int i = 0; i < 2; ++i) {
        lp[static_cast<size_t>(i)].slot = i;
        lp[static_cast<size_t>(i)].connected = true;
        lp[static_cast<size_t>(i)].isHost = (i == 0);
        std::snprintf(lp[static_cast<size_t>(i)].name, sizeof(lp[0].name), i == 0 ? "HOTE" : "CLIENT");
    }
    DeathmatchWorld host, client;
    host.SetupMultiplayerMatch(ha, set, 0, lp, true);
    client.SetupMultiplayerMatch(ca, set, 1, lp, false);
    bool startOk = true;
    for (size_t i = 0; i < host.GetCars().size(); ++i) {
        if (Vector3Distance(host.GetCars()[i].pos, client.GetCars()[i].pos) > 0.01f) startOk = false;
    }

    std::vector<NetDmEventPacket> evs;
    std::vector<NetDmFirePacket> fires;
    int clientDeaths = 0, clientRespawns = 0;
    int fallSeen = 0; float fallLate = 0.0f, fallSide = 0.0f, fallRise = 0.0f;
    bool wasAlive = true;
    int padDiff = 0, dropDiff = 0, dropSeen = 0;
    bool convoySeen = false, lootSeen = false, quakeSeen = false, nitroSeen = false;
    float convoyErr = 0.0f;
    bool goldSeen = false, goldLoot = false;
    for (int i = 0; i < 120 * 120; ++i) {
        const DmTrafficUnit* gold = host.GetCarrier();
        if (i == 62 * 120) host.StartEventForTest(DmCityEvent::StrikeTanker, ha);
        if (i == 65 * 120) goldSeen = gold && gold->isTanker && client.GetCarrier() && client.GetCarrier()->isTanker && Vector3Distance(gold->pos, client.GetCarrier()->pos) < 9.0f;
        if (i == 65 * 120 + 1 && gold) host.SplashForTest(gold->pos, 5.0f, 0.0f, 900.0f, 1, ha);
        if (i == 65 * 120 + 4) goldLoot = !client.GetCarrier() && !host.GetCarrier() && host.IsOrbitalDropActive() == client.IsOrbitalDropActive() && host.GetOrbitalWeapon() == client.GetOrbitalWeapon() && Vector3Distance(host.GetOrbitalDropPos(), client.GetOrbitalDropPos()) < 0.1f;
        if (i == 10 * 120) host.StartEventForTest(DmCityEvent::Convoy, ha);
        if (i == 25 * 120 && host.GetConvoyTruck()) host.SplashForTest(host.GetConvoyTruck()->pos, 5.0f, 0.0f, 900.0f, 1, ha);
        if (i == 35 * 120) host.StartEventForTest(DmCityEvent::Quake, ha);
        if (i == 55 * 120) host.StartEventForTest(DmCityEvent::Overdrive, ha);
        ControlInput hi = host.ComputeCombatAI(host.GetPlayerMutable(), ha, kDt);
        ControlInput ci = client.ComputeCombatAI(client.GetPlayerMutable(), ca, kDt);
        host.Step(kDt, ha, hi, set);
        client.Step(kDt, ca, ci, set);
        host.AudioEvents().Clear();
        client.AudioEvents().Clear();
        evs.clear(); fires.clear();
        client.ConsumeOutgoingDmFires(fires);
        for (const auto& f : fires) host.ApplyRemoteDmFire(f, ha);
        fires.clear();
        host.ConsumeOutgoingDmFires(fires);
        host.ConsumeOutgoingDmEvents(evs);
        for (const auto& f : fires) client.ApplyRemoteDmFire(f, ca);
        for (const auto& e : evs)   client.ApplyHostDmEvent(e, ca);
        if (i % 4 == 0) {
            host.ApplyRemoteCarPacket(client.BuildCarPacket(1));
            for (int c = 0; c < static_cast<int>(host.GetCars().size()); ++c) if (c != 1) client.ApplyRemoteCarPacket(host.BuildCarPacket(c));
        }
        if (i % 24 == 0) client.ApplyTrafficPacket(host.BuildTrafficPacket());
        if (i % 60 == 0) client.ApplyHostDmScoreSync(host.BuildDmScoreSync());
        for (size_t k = 0; k < ha.GetPads().size(); ++k) if (ha.GetPads()[k].weapon != ca.GetPads()[k].weapon) ++padDiff;
        auto drops = [](const DeathmatchWorld& w) { int n = 0; for (const auto& o : w.GetWreckOrbs()) if (o.weapon != DmWeaponKind::None) n += static_cast<int>(o.weapon) * 10 + o.ammo; return n; };
        if (drops(host) != drops(client)) ++dropDiff;
        if (drops(host) > 0) ++dropSeen;
        if (i > 13 * 120 && i < 24 * 120 && host.GetConvoyTruck() && client.GetConvoyTruck()) { convoySeen = true; convoyErr = std::max(convoyErr, Vector3Distance(host.GetConvoyTruck()->pos, client.GetConvoyTruck()->pos)); }
        if (i == 25 * 120 + 5) lootSeen = client.IsOrbitalDropActive() == host.IsOrbitalDropActive() && !client.GetConvoyTruck();
        if (i == 25 * 120 + 300) lootSeen = lootSeen && !client.GetConvoyTruck() && client.IsOrbitalDropActive() == host.IsOrbitalDropActive();
        if (i == 36 * 120) quakeSeen = client.IsQuakeOn() && Vector3Distance(client.GetQuakePos(), host.GetQuakePos()) < 0.1f;
        if (i == 60 * 120) nitroSeen = client.GetOverdrive() > 10.0f && client.GetPlayer().nitro > 0.9f;
        for (size_t k = 0; k < ha.GetBuildings().size() && i % 6 == 0; ++k) { // The same fall on both machines, always downwards
            const CityBuilding& a = ha.GetBuildings()[k]; const CityBuilding& b = ca.GetBuildings()[k];
            if (b.state != CityBuildingState::Collapsing || a.state != CityBuildingState::Collapsing || !a.collapseTold || !b.collapseTold) continue;
            ++fallSeen;
            fallLate = std::max(fallLate, std::fabs(a.collapseTimer - b.collapseTimer));
            fallSide = std::max(fallSide, std::hypot(a.fallDir.x - b.fallDir.x, a.fallDir.y - b.fallDir.y));
            for (int s = 0; s < b.CollapseSections(); ++s) for (int c = 0; c < 4; ++c) {
                const Vector3 p{ (c & 1) ? b.halfW : -b.halfW, b.height * static_cast<float>(s + 1) / static_cast<float>(b.CollapseSections()), (c & 2) ? b.halfD : -b.halfD };
                fallRise = std::max(fallRise, Vector3Transform(p, b.CollapseMatrix(s)).y - b.center.y - p.y);
            }
        }
        const bool alive = client.GetPlayer().alive;
        if (wasAlive && !alive) ++clientDeaths;
        if (!wasAlive && alive) ++clientRespawns;
        wasAlive = alive;
    }
    client.ApplyHostDmScoreSync(host.BuildDmScoreSync());
    float maxErr = 0.0f;
    int hKills = 0, cKills = 0, hDown = 0, cDown = 0, state = 0;
    for (size_t i = 0; i < host.GetCars().size(); ++i) {
        const DmCar& h = host.GetCars()[i];
        const DmCar& c = client.GetCars()[i];
        hKills += h.kills; cKills += c.kills;
        if (h.alive != c.alive) ++state;
        if (h.alive && c.alive) maxErr = std::max(maxErr, Vector3Distance(h.pos, c.pos));
    }
    for (const auto& b : ha.GetBuildings()) if (b.state != CityBuildingState::Intact) ++hDown;
    for (const auto& b : ca.GetBuildings()) if (b.state != CityBuildingState::Intact) ++cDown;
    Check(startOk && hKills == cKills && hKills > 0 && hDown == cDown && state == 0 && maxErr < 6.0f, "HOTE / CLIENT",
          "depart identique=%d kills=%d/%d immeubles=%d/%d etats differents=%d ecart max=%.1f m, client: score=%d morts=%d respawns=%d",
          startOk ? 1 : 0, hKills, cKills, hDown, cDown, state, maxErr, client.GetPlayer().score, clientDeaths, clientRespawns);
    Check(padDiff == 0 && dropDiff < 60 && dropSeen > 0 && convoySeen && convoyErr < 9.0f && lootSeen && quakeSeen && nitroSeen, "NOUVEAUTES CHEZ LE CLIENT", "bornes differentes=%d, armes au sol : %d pas dont %d differents, convoi=%d (ecart %.1f m) butin=%d seisme=%d nitro=%d",
          padDiff, dropSeen, dropDiff, convoySeen, convoyErr, lootSeen, quakeSeen, nitroSeen);
    Check(goldSeen && goldLoot, "CITERNE EN OR CHEZ LE CLIENT", "vue au meme endroit=%d, meme butin=%d", goldSeen, goldLoot);
    Check(fallSeen > 0 && fallLate < 0.05f && fallSide < 0.01f && fallRise < 0.6f, "IMMEUBLES CHEZ LE CLIENT", "%d releves, decalage max=%.3f s, ecart de direction=%.3f, montee max=%.2f m", fallSeen, fallLate, fallSide, fallRise);
}

// Whatever the number of pictures per second (steady or not), over a 120 Hz simulation: the player's car, the camera
// and the other cars must advance evenly on the drawn pictures, and drawing must not change the match
void TestSmoothView() {
    CityArena arena;
    arena.BuildCPUOnly(2077u, DmCity::Neon);
    const Settings s = TestSettings(6);
    static const VehicleAssets vehicles; // Never read by the chase view
    struct Gauge { // Change of apparent speed from one picture to the next, in % of the speed
        Vector3 last{};
        float   lastSpeed = -1.0f, change = 0.0f, total = 0.0f;
        void Add(Vector3 p, float dt, bool valid) {
            const float v = std::hypot(p.x - last.x, p.z - last.z) / dt;
            last = p;
            if (!valid || v > 110.0f) { lastSpeed = -1.0f; return; } // Respawn or cut
            if (lastSpeed >= 0.0f) { change += std::fabs(v - lastSpeed); total += v; }
            lastSpeed = v;
        }
        float Percent() const { return 100.0f * change / std::max(0.01f, total); }
    };
    // 0 = pace drifting between 60 and 240, -1 = jumps between 165 and 90 with a trembling clock (frame pacer included)
    for (const float hz : { 30.0f, 60.0f, 75.0f, 90.0f, 120.0f, 144.0f, 165.0f, 240.0f, 360.0f, 0.0f, -1.0f }) {
        DeathmatchWorld dm;
        dm.SetupMatch(arena, s, true);
        Renderer   view; // Camera only: nothing is drawn, no window needed
        FramePacer pacer;
        Gauge  raw, me, cam, others[5];
        float  acc = 0.0f;
        double real = 0.0, shown = 0.0, drift = 0.0;
        bool   restored = true;
        for (int f = 0; real < 20.0; ++f) {
            const float t = static_cast<float>(real);
            float dt = 1.0f / hz, frame = dt;
            if (hz == 0.0f) frame = dt = 1.0f / (150.0f + 90.0f * std::sin(t * 1.5f));
            if (hz < 0.0f) {
                dt    = 1.0f / ((static_cast<int>(t) & 1) ? 90.0f : 165.0f);
                frame = pacer.Smooth(dt * (1.0f + 0.10f * std::sin(f * 2.4f)));
            }
            real  += dt;
            shown += frame;
            if (t > 1.0f) drift = std::max(drift, std::fabs(real - shown));
            for (acc += frame; acc >= kDt; acc -= kDt) { dm.Step(kDt, arena, ControlInput{}, s); dm.AudioEvents().Clear(); }
            const DmCar&  c    = dm.GetPlayer();
            const Vector3 pos  = c.pos;
            const float   left = dm.GetTimeRemaining();
            const bool    ok   = t > 2.0f && c.alive;
            raw.Add(pos, dt, ok);
            dm.BeginSmoothView(acc / kDt);
            view.UpdateDeathmatchCamera(frame, dm, arena, vehicles, CameraMode::Chase, false, false);
            me.Add(c.pos, dt, ok);
            cam.Add(view.GetCamera().position, dt, ok && dm.GetPostFx().shakeIntensity < 0.01f);
            for (int k = 0; k < 5; ++k) others[k].Add(dm.GetCars()[static_cast<size_t>(k + 1)].pos, dt, t > 2.0f && dm.GetCars()[static_cast<size_t>(k + 1)].alive);
            dm.EndSmoothView();
            restored = restored && c.pos.x == pos.x && c.pos.y == pos.y && c.pos.z == pos.z && dm.GetTimeRemaining() == left;
        }
        float rest = 0.0f;
        for (const Gauge& g : others) rest = std::max(rest, g.Percent());
        char pace[24];
        if (hz > 0.0f) std::snprintf(pace, sizeof(pace), "FLUIDITE %.0f HZ", hz);
        else           std::snprintf(pace, sizeof(pace), hz == 0.0f ? "FLUIDITE 60 A 240 HZ" : "FLUIDITE 165 <> 90");
        const float limit = hz < 0.0f ? 8.0f : 6.0f;
        Check(restored && me.Percent() < limit && cam.Percent() < limit && rest < limit && drift < 0.03, pace,
              "a-coups : ma voiture %.1f %% (%.1f %% sans lissage), camera %.1f %%, autres voitures %.1f %% au pire, retard max %.0f ms",
              me.Percent(), raw.Percent(), cam.Percent(), rest, drift * 1000.0);
    }
}
// Same exchange through two real NetSession over UDP (127.0.0.1), with one packet out of 7 lost on purpose
void TestLanLoopback() {
    NetSession hn, cn;
    Settings hs = TestSettings(6);
    hs.dmCitySeed      = 4242u;
    hs.dmFormat        = DmWinFormat::TimeOnly;
    hs.dmTimeLimitSec  = 180;
    hs.dmKillLimit     = 25;
    hs.dmAmbiance      = DmAmbiance::NeonRain;
    hs.dmCity          = DmCity::Miami;
    std::snprintf(hs.playerName, sizeof(hs.playerName), "HOTE");
    Settings cs = TestSettings(6);
    std::snprintf(cs.playerName, sizeof(cs.playerName), "CLIENT");
    uint16_t port = 27061;
    bool up = hn.CreateLanLobby(hs, port);
    if (!up) { port = 27062; up = hn.CreateLanLobby(hs, port); }
    up = up && cn.JoinLanLobby("127.0.0.1", cs, port);
    auto pump = [&]() { hn.Update(0.016f); cn.Update(0.016f); };
    for (int t = 0; t < 60 && up && hn.GetConnectedCount() < 2; ++t) pump();
    cn.SetLocalLobbyState(true, DmArchetype::Interceptor, 1, "CLIENT");
    for (int t = 0; t < 60; ++t) pump();
    const NetRaceConfig rc = cn.GetRaceConfig();
    const bool cfgOk = up && rc.dmCitySeed == 4242u && rc.dmTimeLimitSec == 180 && rc.dmKillLimit == 25 && rc.dmBotCount == 6
                    && rc.dmFormat == DmWinFormat::TimeOnly && rc.dmAmbiance == DmAmbiance::NeonRain && rc.dmCity == DmCity::Miami
                    && hn.GetPlayers()[1].vehicle == DmArchetype::Interceptor;

    NetRaceConfig dec{};
    DmArchetype decVeh = DmArchetype::ArmoredMuscle;
    bool decRace = false;
    const bool metaOk = NetSession::DecodeEosLobbyConfig(NetSession::EncodeEosLobbyConfig(rc, DmArchetype::Juggernaut, true), dec, decVeh, decRace)
                     && dec.dmCitySeed == 4242u && dec.dmCity == DmCity::Miami && dec.dmKillLimit == 25
                     && dec.dmTimeLimitSec == 180 && decVeh == DmArchetype::Juggernaut && decRace;

    NetRaceConfig sc{};
    int slot = -1;
    bool started = up && hn.HostStartRace(99u);
    if (started) {
        started = false;
        for (int t = 0; t < 60 && !started; ++t) { pump(); started = cn.ConsumeRaceStartedEvent(sc, slot); }
    }
    Check(cfgOk && metaOk && started && slot == 1, "LAN SALON", "reglages=%d annonce EOS=%d depart=%d place=%d",
          cfgOk ? 1 : 0, metaOk ? 1 : 0, started ? 1 : 0, slot);
    if (!started) return;

    hn.SetDebugPacketLoss(7);
    cn.SetDebugPacketLoss(7);
    CityArena ha, ca;
    ha.BuildCPUOnly(4242u, DmCity::Miami);
    ca.BuildCPUOnly(4242u, DmCity::Miami);
    DeathmatchWorld host, client;
    host.SetupMultiplayerMatch(ha, hs, 0, hn.GetPlayers(), true);
    client.SetupMultiplayerMatch(ca, hs, 1, cn.GetPlayers(), false);

    std::vector<NetDmEventPacket> evs;
    std::vector<NetDmFirePacket> fires;
    std::vector<NetCarPacket> cars;
    std::vector<NetDmPedPacket> peds;
    int pedSeen = 0, pedBad = 0, skewered = 0;
    int sent[16] = {}, got[16] = {};
    int firesAtHost = 0;
    const int steps = 120 * 60;
    for (int i = 0; i < steps + 240; ++i) {
        const bool play = (i < steps); // Then 2 s without any new event, for the last resends
        if (play) {
            host.Step(kDt, ha, host.ComputeCombatAI(host.GetPlayerMutable(), ha, kDt), hs);
            client.Step(kDt, ca, client.ComputeCombatAI(client.GetPlayerMutable(), ca, kDt), hs);
            host.AudioEvents().Clear();
            client.AudioEvents().Clear();
            fires.clear(); client.ConsumeOutgoingDmFires(fires);
            for (const auto& f : fires) cn.SendDmFire(f);
            fires.clear(); host.ConsumeOutgoingDmFires(fires);
            for (const auto& f : fires) hn.SendDmFire(f);
            evs.clear(); host.ConsumeOutgoingDmEvents(evs);
            for (const auto& e : evs) { ++sent[e.kind & 15]; hn.HostBroadcastDmEvent(e); }
            if (i % 6 == 0) {
                cn.SendLocalCarState(client.BuildCarPacket(1));
                cars.clear();
                for (int c = 0; c < static_cast<int>(host.GetCars().size()); ++c) cars.push_back(host.BuildCarPacket(c));
                hn.HostBroadcastCarStates(cars);
            }
        }
        if (i % 24 == 0) {
            hn.HostBroadcastDmScoreSync(host.BuildDmScoreSync());
            hn.HostBroadcastDmTraffic(host.BuildTrafficPacket());
        }
        if (i % 6 == 0) for (int k = 0; k < 2; ++k) hn.HostBroadcastDmPeds(host.BuildPedPacket());
        hn.Update(kDt);
        cn.Update(kDt);
        hn.ConsumeCarPackets(cars);
        for (const auto& c : cars) host.ApplyRemoteCarPacket(c);
        cn.ConsumeCarPackets(cars);
        for (const auto& c : cars) client.ApplyRemoteCarPacket(c);
        hn.ConsumeDmFirePackets(fires);
        firesAtHost += static_cast<int>(fires.size());
        for (const auto& f : fires) host.ApplyRemoteDmFire(f, ha);
        cn.ConsumeDmFirePackets(fires);
        for (const auto& f : fires) client.ApplyRemoteDmFire(f, ca);
        cn.ConsumeDmEventPackets(evs);
        for (const auto& e : evs) { ++got[e.kind & 15]; client.ApplyHostDmEvent(e, ca); }
        NetDmScoreSyncPacket ss{};
        if (cn.ConsumeDmScoreSync(ss)) client.ApplyHostDmScoreSync(ss);
        NetDmTrafficPacket tr{};
        if (cn.ConsumeDmTraffic(tr)) client.ApplyTrafficPacket(tr);
        cn.ConsumeDmPeds(peds);
        for (const auto& p : peds) client.ApplyPedPacket(p);
        if (play && i > 240 && i % 60 == 0) { // Same crowd, same skewers on both machines
            for (size_t k = 0; k < host.GetPeds().size(); ++k) {
                const DmPedestrian& a = host.GetPeds()[k]; const DmPedestrian& b = client.GetPeds()[k];
                ++pedSeen;
                if (a.state != b.state || (a.state == PedState::Impaled && a.carId != b.carId) || (a.state <= PedState::Panic && std::hypot(a.pos.x - b.pos.x, a.pos.z - b.pos.z) > 5.0f)) ++pedBad;
            }
            for (const auto& c : host.GetCars()) skewered = std::max(skewered, c.skewered);
        }
    }
    Check(pedSeen > 0 && pedBad * 100 < pedSeen * 6, "LAN PIETONS", "%d comparaisons, differences passageres=%.1f%%, brochette max=%d", pedSeen, 100.0f * static_cast<float>(pedBad) / static_cast<float>(std::max(1, pedSeen)), skewered);
    int missing = 0, total = 0;
    for (int k = 2; k < 16; ++k) { missing += std::abs(sent[k] - got[k]); total += sent[k]; }
    int hKills = 0, cKills = 0, hDown = 0, cDown = 0;
    for (const auto& c : host.GetCars())   hKills += c.kills;
    for (const auto& c : client.GetCars()) cKills += c.kills;
    for (const auto& b : ha.GetBuildings()) if (b.state != CityBuildingState::Intact) ++hDown;
    for (const auto& b : ca.GetBuildings()) if (b.state != CityBuildingState::Intact) ++cDown;
    Check(missing == 0 && total > 0 && firesAtHost > 0 && hKills == cKills && hKills > 0 && hDown == cDown, "LAN COMBAT",
          "60 s avec 1 paquet sur 7 perdu: evenements=%d manquants=%d (explosions %d/%d, immeubles %d/%d, ville %d/%d) tirs recus=%d kills=%d/%d",
          total, missing, got[2], sent[2], cDown, hDown, got[6], sent[6], firesAtHost, hKills, cKills);

    // The client leaves: the host replaces it with a bot and the match goes on
    hn.SetDebugPacketLoss(0);
    cn.SetDebugPacketLoss(0);
    cn.LeaveLobby();
    for (int t = 0; t < 30 && hn.GetPlayers()[1].connected; ++t) hn.Update(0.016f);
    const bool left = !hn.GetPlayers()[1].connected;
    host.ConvertToBot(1);
    float moved = 0.0f;
    Vector3 last = host.GetCars()[1].pos;
    for (int i = 0; i < 120 * 10; ++i) {
        host.Step(kDt, ha, ControlInput{}, hs);
        host.AudioEvents().Clear();
        const float d = Vector3Distance(host.GetCars()[1].pos, last);
        if (d < 5.0f) moved += d;
        last = host.GetCars()[1].pos;
    }
    Check(left && moved > 40.0f, "LAN DEPART JOUEUR", "depart vu par l'hote=%d, bot de remplacement: %.0f m en 10 s", left ? 1 : 0, moved);
    cn.Shutdown();
    hn.Shutdown();
}

// Nothing may hang over the ring road nor show through the ceiling of a tunnel, standing or falling
void TestUnderground() {
    static const char* kNames[3] = { "NEON CITY", "MIAMI", "HONG KONG" };
    for (int c = 0; c < 3; ++c) {
        int over = 0, tunnel = 0, falling = 0, count = 0;
        float highest = -9.0f, lowest = 0.0f;
        for (uint32_t seed : { 1u, 2077u, 31337u }) {
            CityArena a;
            a.BuildCPUOnly(seed, static_cast<DmCity>(c));
            for (const auto& b : a.GetBuildings()) {
                for (int simple = 0; simple < 2; ++simple) {
                    ArenaMeshBuilder g, n;
                    std::vector<CityScreen> sc;
                    BuildCityBuildingMesh(a, b, b.id, g, n, sc, simple != 0);
                    float o = 0.0f, low = 0.0f;
                    for (const auto* m : { &g.verts, &n.verts }) for (size_t i = 0; i + 8 < m->size(); i += 9) for (int s = 0; s < 15; ++s) {
                        static const float W[15][2] = { { 1, 0 }, { 0, 1 }, { 0, 0 }, { .5f, .5f }, { 0, .5f }, { .5f, 0 }, { .75f, .25f }, { .25f, .75f }, { 0, .75f }, { 0, .25f }, { .75f, 0 }, { .25f, 0 }, { .33f, .33f }, { .15f, .7f }, { .7f, .15f } };
                        float p[3];
                        for (size_t k = 0; k < 3; ++k) p[k] = (*m)[i + k] * W[s][0] + (*m)[i + 3 + k] * W[s][1] + (*m)[i + 6 + k] * (1.0f - W[s][0] - W[s][1]);
                        const Vector3 w = b.PointToWorld(p[0], p[1], p[2]);
                        const Vector2 q = a.ToPlan(w.x, w.z);
                        const float   ry = a.RelativeY(w);
                        if (ry > kDM.ringRoadY - 1.0f && ry < kDM.ringRoadY + 9.0f) o = std::max(o, kDM.ringRoadHalfWidth - std::fabs(RingDist(q.x, q.y)));
                        if (InTunnelFlat(q.x, q.y)) low = std::min(low, ry - (kDM.tunnelY + kDM.tunnelClearance));
                    }
                    over   += o > 0.05f ? 1 : 0;
                    tunnel += low < -0.02f ? 1 : 0;
                    lowest = std::min(lowest, low);
                }
                // Falling, nothing is drawn below this plane
                const Vector4 up = a.CollapseClip(b);
                const float   r = b.halfW + b.halfD + b.FallLength();
                bool bad = false;
                for (int k = 0; k < 144; ++k) {
                    const float an = static_cast<float>(k % 24) * PI / 12.0f, d = r * static_cast<float>(1 + k / 24) / 6.0f, x = b.center.x + std::sin(an) * d, z = b.center.z + std::cos(an) * d;
                    const Vector2 q = a.ToPlan(x, z);
                    const float   py = (up.w - up.x * x - up.z * z) / up.y;
                    bad = bad || (InTunnelFlat(q.x, q.y) && py - a.TerrainY(x, z) < kDM.tunnelY + kDM.tunnelClearance);
                }
                falling += bad ? 1 : 0;
                const float cut = (up.w - up.x * b.center.x - up.z * b.center.z) / up.y - a.TerrainY(b.center.x, b.center.z);
                highest = std::max(highest, cut);
                ++count;
            }
        }
        Check(over == 0 && tunnel == 0 && falling == 0, "TUNNELS ET ROCADE", "%s : %d immeubles, au-dessus de la rocade=%d, dans un tunnel=%d, effondrement dans un tunnel=%d (marge %.2f m, coupe la plus haute %.1f m)", kNames[c], count, over, tunnel, falling, lowest, highest);
    }
}

void TestAutoScale() {
    auto run = [](AutoScale& s, float sec, auto cost) { for (float t = 0.0f; t < sec;) { const float dt = std::max(1.0f / 60.0f, cost(s.Percent())); s.Update(dt, 60.0f, 60.0f); t += dt; } };
    // Aiming at 200 without vsync: 330 FPS worth of a small card at full definition is left alone, 140 comes down once and stays there
    auto aim = [](AutoScale& s, float full, int& moves) { int was = s.Percent(); for (float t = 0.0f; t < 90.0f;) { const float p = static_cast<float>(s.Percent()) / 100.0f, dt = full * (0.2f + 0.8f * p * p); s.Update(dt, 200.0f, 0.0f); t += dt; if (s.Percent() != was) { ++moves; was = s.Percent(); } } return 1.0f / (full * (0.2f + 0.8f * was * was / 10000.0f)); };
    AutoScale quick, small;
    int quickMoves = 0, smallMoves = 0;
    const float quickFps = aim(quick, 1.0f / 330.0f, quickMoves), smallFps = aim(small, 1.0f / 140.0f, smallMoves);
    Check(quickMoves == 0 && quickFps > 300.0f && smallFps >= 192.0f && smallFps < 230.0f && smallMoves < 10, "FPS VISES", "200 vises : %.0f FPS (%d changements), puis %.0f FPS a %d%% (%d changements)",
          quickFps, quickMoves, smallFps, small.Percent(), smallMoves);
    AutoScale weak, cpu, fine, late;
    int changes = 0, last = 100;
    run(weak, 90.0f, [&](int p) { if (p != last) { ++changes; last = p; } return 0.0245f * static_cast<float>(p) * static_cast<float>(p) / 10000.0f; });
    run(cpu, 20.0f, [](int) { return 0.025f; });
    run(fine, 20.0f, [](int) { return 0.010f; });
    run(late, 6.0f, [](int p) { return 0.022f * static_cast<float>(p) / 100.0f; });
    const int low = late.Percent();
    run(late, 90.0f, [](int) { return 0.010f; });
    Check(weak.Percent() >= 75 && weak.Percent() <= 90 && changes < 20 && cpu.Percent() == 100 && fine.Percent() == 100 && low < 90 && late.Percent() == 100, "DEFINITION AUTO",
          "carte lente=%d%% (%d changements en 90 s), processeur lent=%d%%, PC rapide=%d%%, retour %d%% puis %d%%", weak.Percent(), changes, cpu.Percent(), fine.Percent(), low, late.Percent());
}

void TestCityLife(Rig& r) {
    ControlInput in{};
    // Nitro: faster, and the gauge empties
    r.Reset();
    r.Place(0, { -60.0f, 0.0f, -300.0f }, 0.0f);
    in.throttle = 1.0f;
    float v[2] = {}, left = 0.0f;
    for (int pass = 0; pass < 2; ++pass) {
        r.Place(0, { -60.0f, 0.0f, -300.0f }, 0.0f);
        r.Car(0).nitro = 1.0f; r.Car(0).nitroOn = false;
        in.nitro = pass == 1;
        for (int i = 0; i < 240; ++i) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
        v[pass] = r.Car(0).forwardSpeed; left = r.Car(0).nitro;
    }
    Check(v[1] > v[0] * 1.15f && left > 0.15f && left < 0.45f, "NITRO", "2 s : %.0f m/s sans, %.0f m/s avec, jauge restante=%.0f%%", v[0], v[1], left * 100.0f);

    // Near miss: brushing past a parked car, but not from far away
    float gain[2] = {};
    for (int pass = 0; pass < 2; ++pass) {
        r.Reset();
        r.Place(0, { -60.0f, 0.0f, -130.0f }, 0.0f);
        r.Place(1, { -60.0f + (pass == 0 ? 4.6f : 9.0f), 0.0f, -100.0f }, 0.0f);
        r.Car(0).forwardSpeed = 40.0f; r.Car(0).vel = { 0, 0, 40.0f };
        in = ControlInput{}; in.throttle = 1.0f;
        const float n0 = r.Car(0).nitro;
        for (int i = 0; i < 150; ++i) r.dm.UpdateCarForTest(0, in, r.arena, kDt);
        gain[pass] = r.Car(0).nitro - n0;
    }
    Check(gain[0] > 0.12f && gain[1] < 0.06f, "FROLEMENT", "a 0.8 m : +%.0f%%, a 5 m : +%.0f%%", gain[0] * 100.0f, gain[1] * 100.0f);

    // Pedestrians: on the spikes with them, thrown away without them, lost with the car
    int on[2] = {}, fly[2] = {}, pts[2] = {}, hidden = 0;
    float mult = 0.0f;
    for (int pass = 0; pass < 2; ++pass) {
        r.set.Car().spikes = pass == 0;
        r.Reset();
        r.Place(0, { -60.0f, 0.0f, -130.0f }, 0.0f);
        r.Car(0).look = r.set.FullLook();
        for (int k = 0; k < 10; ++k) r.dm.PlacePedForTest(k, { -60.0f + 0.3f * static_cast<float>(k % 3 - 1), 0.0f, -105.0f + 1.5f * static_cast<float>(k) });
        for (int i = 0; i < 190; ++i) { r.Car(0).vel = { 0, 0, 30.0f }; r.Car(0).forwardSpeed = 30.0f; r.dm.Step(kDt, r.arena, ControlInput{}, r.set); }
        for (int k = 0; k < 10; ++k) { on[pass] += r.dm.GetPeds()[static_cast<size_t>(k)].state == PedState::Impaled; fly[pass] += r.dm.GetPeds()[static_cast<size_t>(k)].state == PedState::Flying; }
        pts[pass] = r.Car(0).score;
        if (pass == 0) mult = r.Car(0).GetPointsMult();
    }
    r.set.Car().spikes = true;
    r.Reset();
    for (int k = 0; k < 8; ++k) r.dm.ImpaleForTest(k, 0);
    r.Run(0.1f);
    const int before = r.Car(0).skewered;
    r.dm.ApplyDamageToCar(r.Car(0), 999.0f, 1, DmWeaponKind::None, r.arena, { 0, 0, 1 }, true);
    r.Run(0.1f);
    for (int k = 0; k < 8; ++k) hidden += r.dm.GetPeds()[static_cast<size_t>(k)].state == PedState::Impaled;
    Check(on[0] >= 5 && on[1] == 0 && fly[1] >= 5 && pts[0] > pts[1] && std::fabs(mult - 1.0f - kDM.skewerMultStep * static_cast<float>(on[0])) < 0.01f && before == 8 && hidden == 0, "PIETONS",
          "avec pointes %d empales (points x%.2f, +%d), sans pointes %d projetes (+%d), explosion : %d puis %d", on[0], mult, pts[0], fly[1], pts[1], before, hidden);
    int walking = 0;
    float far = 0.0f;
    r.Reset();
    std::vector<Vector3> p0;
    for (const auto& p : r.dm.GetPeds()) p0.push_back(p.pos);
    r.Run(20.0f);
    int wrong = 0;
    for (size_t i = 0; i < p0.size(); ++i) {
        const DmPedestrian& p = r.dm.GetPeds()[i];
        if (p.state != PedState::Walk) continue;
        ++walking;
        far += Vector3Distance(p.pos, p0[i]);
        const Vector2 q = r.arena.ToPlan(p.pos.x, p.pos.z);
        wrong += (r.arena.SurfaceAt(q.x, q.y) != CityArena::Surface::Paving) ? 1 : 0;
    }
    Check(walking > static_cast<int>(p0.size()) * 8 / 10 && far / static_cast<float>(std::max(1, walking)) > 6.0f && wrong * 50 < walking, "PROMENEURS", "%d/%d marchent, %.0f m en moyenne en 20 s, hors trottoir=%d",
          walking, static_cast<int>(p0.size()), far / static_cast<float>(std::max(1, walking)), wrong);

    // Wrecking ball: the cable breaks under fire, the ball crushes the car waiting in the avenue
    int cities = 0, balls = 0;
    for (int c = 0; c < 3; ++c) for (uint32_t s : { 1u, 42u, 2077u }) { CityArena a; a.BuildCPUOnly(s, static_cast<DmCity>(c)); balls += static_cast<int>(a.GetCranes().size()); cities += a.GetCranes().size() >= 2 ? 1 : 0; }
    r.Reset();
    bool dropped = false, hit = false, aimed = false;
    float ballDist = 0.0f;
    CityArena home;
    home.BuildCPUOnly(1u, DmCity::Neon);
    r.dm.SetupMatch(home, r.set, false);
    for (auto& c : r.dm.GetCarsMutable()) c.isPlayer = true;
    if (!home.GetCranes().empty()) {
        const CityCrane cr = home.GetCranes()[0];
        const Vector3 a = home.ToWorld(cr.plan.x + (cr.alongU ? -45.0f : 0.0f), cr.plan.y + (cr.alongU ? 0.0f : -45.0f), 0.0f);
        const Vector3 t = home.ToWorld(cr.plan.x + (cr.alongU ? 50.0f : 0.0f), cr.plan.y + (cr.alongU ? 0.0f : 50.0f), 0.0f);
        const float yaw = std::atan2(cr.ball.x - a.x, cr.ball.z - a.z);
        r.Place(0, a, yaw); r.Place(1, t, 0.0f);
        in = ControlInput{}; in.firePrimary = true;
        for (int i = 0; i < 360 && !dropped; ++i) { r.dm.UpdateCarForTest(0, in, home, kDt); dropped = r.dm.GetBalls()[0].state != DmWreckingBall::State::Hanging; }
        aimed = std::fabs(r.Car(0).turretYaw) < 0.3f;
        const float hd = r.dm.GetBalls()[0].heading; // The car waits on the way of the ball
        Vector3 w{ cr.ball.x + std::sin(hd) * 14.0f, 0.0f, cr.ball.z + std::cos(hd) * 14.0f };
        w.y = home.TerrainY(w.x, w.z);
        if (dropped) r.Place(1, w, 0.0f);
        const float hp = r.Car(1).hp;
        for (int i = 0; i < 480 && !hit; ++i) { r.dm.Step(kDt, home, ControlInput{}, r.set); hit = !r.Car(1).alive || r.Car(1).hp < hp - 60.0f; ballDist = std::max(ballDist, std::hypot(r.dm.GetBalls()[0].pos.x - cr.ball.x, r.dm.GetBalls()[0].pos.z - cr.ball.z)); }
    }
    Check(cities == 9 && dropped && aimed && hit, "BOULE DE DEMOLITION", "villes avec grues=%d/9 (%d grues), cable coupe=%d, voiture ecrasee=%d apres %.0f m", cities, balls, dropped ? 1 : 0, hit ? 1 : 0, ballDist);

    // Its way is drawn at random, and it never damages a building
    int ways = 0, harmed = 0, rolls = 0;
    float shortest = 1e9f;
    for (int c = 0; c < 3; ++c) {
        CityArena a;
        a.BuildCPUOnly(42u, static_cast<DmCity>(c));
        std::vector<float> seen;
        for (int k = 0; k < 8 && !a.GetCranes().empty(); ++k) {
            DeathmatchWorld w;
            w.SetupMatch(a, r.set, false);
            for (int j = 0; j < k * 7; ++j) w.Step(kDt, a, ControlInput{}, r.set);
            float hp0 = 0.0f, hp1 = 0.0f;
            for (const auto& b : a.GetBuildings()) hp0 += b.hp;
            w.DropCraneForTest(0, 0, a);
            seen.push_back(w.GetBalls()[0].heading);
            const Vector3 from = w.GetBalls()[0].pos;
            float reach = 0.0f;
            for (int j = 0; j < 600 && w.GetBalls()[0].state != DmWreckingBall::State::Gone; ++j) { w.UpdateCranesForTest(a, kDt); reach = std::max(reach, std::hypot(w.GetBalls()[0].pos.x - from.x, w.GetBalls()[0].pos.z - from.z)); }
            for (const auto& b : a.GetBuildings()) hp1 += b.hp;
            if (std::fabs(hp0 - hp1) > 0.5f) ++harmed;
            shortest = std::min(shortest, reach);
            ++rolls;
        }
        std::sort(seen.begin(), seen.end());
        for (size_t i = 1; i < seen.size(); ++i) if (seen[i] - seen[i - 1] > 0.05f) ++ways;
    }
    Check(ways >= 9 && harmed == 0 && shortest > 25.0f, "BOULE AU HASARD", "%d lachers, %d directions differentes, trajet le plus court %.0f m, immeubles abimes=%d", rolls, ways, shortest, harmed);

    // Mad tanker: comes by itself, resists a little, then destroys what is around it
    r.Reset();
    r.dm.SpawnTankerForTest(r.arena);
    const bool came = r.dm.IsTankerActive();
    const Vector3 at = r.dm.GetTankerPos();
    r.Place(1, { at.x + 6.0f, at.y, at.z + 6.0f }, 0.0f);
    r.dm.SplashForTest(at, 5.0f, 40.0f, 60.0f, 0, r.arena);
    const bool holds = r.dm.IsTankerActive();
    for (int k = 0; k < 3; ++k) r.dm.SplashForTest(at, 5.0f, 0.0f, 60.0f, 0, r.arena);
    Check(came && holds && !r.dm.IsTankerActive() && !r.Car(1).alive && r.Car(0).score >= kDM.ptsTanker, "CITERNE FOLLE", "arrivee=%d, resiste a une roquette=%d, voisin detruit=%d, points=%d", came ? 1 : 0, holds ? 1 : 0, r.Car(1).alive ? 0 : 1, r.Car(0).score);

    // Domino effect: the falling tower brings down the neighbour it lands on, never more than three in a row
    int longest = 0, falls = 0, dominoes = 0;
    CityArena a;
    for (uint32_t seed : { 5u, 6u }) {
        a.BuildCPUOnly(seed, DmCity::Neon);
        DeathmatchWorld w;
        w.SetupMatch(a, r.set, false);
        for (int k = 0; k < 20; ++k) {
            const int bi = (k * 37) % static_cast<int>(a.GetBuildings().size());
            const CityBuilding& b = a.GetBuildings()[static_cast<size_t>(bi)];
            if (b.state != CityBuildingState::Intact || b.height < 24.0f) continue;
            ++falls;
            for (auto& o : a.GetBuildings()) if (o.state == CityBuildingState::Intact) o.hp = std::min(o.hp, 80.0f);
            a.StartCollapse(bi, 0, { std::sin(static_cast<float>(k)), std::cos(static_cast<float>(k)) }, 0);
            for (int i = 0; i < 2400; ++i) w.Step(kDt, a, ControlInput{}, r.set);
        }
        for (const auto& b : a.GetBuildings()) { longest = std::max(longest, b.state == CityBuildingState::Intact ? 0 : b.chainDepth + 1); dominoes += b.chainDepth > 0; }
    }
    Check(falls > 10 && dominoes > 0 && longest <= kDM.collapseChainMax, "EFFET DOMINO", "%d tours abattues, %d voisines entrainees, chaine la plus longue=%d", falls, dominoes, longest);
}

// Ruins: laid on the slope of the street, nothing to see under them, cars climb them from every side
void TestRuins() {
    int bad = 0, blocked = 0, count = 0, steepest = 0;
    float before = 0.0f, rim = -1e9f;
    for (const uint32_t seed : { 2077u, 42u, 7u }) {
        CityArena a;
        a.BuildCPUOnly(seed, DmCity::HongKong);
        for (size_t i = 0; i < a.GetBuildings().size(); ++i) {
            CityBuilding& b = a.GetBuildings()[i];
            b.state = CityBuildingState::Rubble;
            ++count;
            const auto ground = [&](float lx, float lz) { const Vector3 w = b.PointToWorld(lx, 0.0f, lz); return a.TerrainY(w.x, w.z) - b.center.y; };
            ArenaMeshBuilder g;
            BuildRuinHeapMesh(b.halfW * 1.02f, b.halfD * 1.02f, kDM.rubbleHeight * 1.15f, ground, g);
            bool in = false;
            for (size_t k = 0; k + 2 < g.verts.size(); k += 3) { // Every point of the outer ring is buried, none hangs above it
                const float x = g.verts[k], z = g.verts[k + 2], up = g.verts[k + 1] - ground(x, z);
                if (std::max(std::fabs(x) / b.halfW, std::fabs(z) / b.halfD) > 1.0f && up < -1.0f) in = true;
                if (up > kDM.rubbleHeight * 1.5f) ++bad;
            }
            if (!in) ++bad;
            for (int s = 0; s < 4; ++s) { // From the middle of each side to the top
                const float ux = s < 2 ? (s ? 1.0f : -1.0f) : 0.0f, uz = s < 2 ? 0.0f : (s == 2 ? 1.0f : -1.0f);
                const Vector3 foot = b.PointToWorld(ux * b.halfW, 0.0f, uz * b.halfD);
                float y = a.TerrainY(foot.x, foot.z);
                const float gap = b.center.y - y;
                if (seed == 2077u && gap > before) { before = gap; steepest = static_cast<int>(i); }
                rim = std::max(rim, a.GroundHeightAt({ foot.x, y, foot.z }) - y);
                for (float t = 1.0f; t >= 0.0f; t -= 0.02f) {
                    const Vector3 p = b.PointToWorld(ux * t * b.halfW, 0.0f, uz * t * b.halfD);
                    y = a.GroundHeightAt({ p.x, y, p.z });
                }
                if (y < a.TerrainY(b.center.x, b.center.z) + kDM.rubbleHeight - 0.1f) ++blocked;
            }
        }
    }
    Check(bad == 0 && blocked == 0 && rim < 0.35f, "RUINES", "%d immeubles en pente, %d ruines decollees, %d cotes infranchissables, bord a %.2f m du sol (avant : jusqu'a %.1f m, immeuble %d)", count, bad, blocked, rim, before, steepest);
}

// What is drawn stops the shots: slip roads with their walls, kickers, ruins. And nobody is hidden by the road under their own wheels
void TestSight() {
    for (const DmCity city : { DmCity::Neon, DmCity::Miami, DmCity::HongKong }) {
        CityArena a;
        a.BuildCPUOnly(2077u, city);
        float hd = 0.0f; int hb = -1;
        int through = 0, wrong = 0, shots = 0, blind = 0, pairs = 0, crest = 0;
        float firstA = 0.0f;
        for (int side = 0; side < 4; ++side) for (float dir : { -1.0f, 1.0f }) {
            const float sg = (side & 1) ? -1.0f : 1.0f, lat0 = DeckInner() - kSlipWidth, mid = DeckInner() - 0.5f * kSlipWidth;
            auto P = [&](float s, float lat, float y) { return side < 2 ? a.ToWorld(sg * lat, dir * s, y) : a.ToWorld(dir * s, sg * lat, y); };
            for (float s = 167.0f; s > 74.0f; s -= 1.0f) for (float y : { 1.2f, 2.4f }) { // Across the ramp, from the street to its other side
                const float wall = SlipHeight(s) + (SlipHeight(s) > 0.5f ? kDM.railSightHeight : 0.0f);
                const bool  hit  = a.RaycastLOS(P(s, lat0 - 1.5f, y), P(s, DeckInner() + 1.0f, y), hd, hb);
                ++shots;
                if (wall > y + 0.15f && !hit) { ++through; firstA = s; }
                if (wall < y - 0.25f && SlipHeight(s) < y - 0.95f && hit) ++wrong;
            }
            for (float s = 172.0f; s > 60.0f; s -= 8.0f) for (float t = 172.0f; t > 60.0f; t -= 8.0f) for (float o : { -3.0f, 3.0f }) { // Two cars on the ramp
                if (s == t) continue;
                ++pairs;
                float over = 1e9f, sure = 1e9f; // Lowest passage of the line above the road: the top of the climb really hides what is behind it
                const Vector3 e0 = P(s, mid, SlipHeight(s) + 1.4f), e1 = P(t, mid + o, SlipHeight(t) + 1.0f);
                for (float k = 0.0f; k <= 1.0f; k += 0.01f) { // In the world: the streets bend and climb under a straight shot
                    const Vector3 w = Vector3Lerp(e0, e1, k);
                    const Vector2 q = a.ToPlan(w.x, w.z);
                    const SidePos  at = ToSide(q.x, q.y);
                    const float    aa = std::fabs(at.a);
                    const float    edge = SlipHeight(aa) > 0.3f ? std::min(DeckInner() - at.lat, at.lat - SlipInner(aa)) : 9.0f; // The line may leave by the side, over the guardrail (0.4 m wide)
                    const float    y = a.RelativeY(w) - SlipHeight(aa);
                    over = std::min(over, y - (edge < 0.5f ? kDM.railSightHeight : 0.0f)); // At worst
                    sure = std::min(sure, y - (edge > 0.05f && edge < 0.3f ? kDM.railSightHeight : 0.0f)); // For certain
                }
                const bool hit = a.RaycastLOS(e0, e1, hd, hb);
                crest += sure < -0.2f;
                if (sure < -0.2f && !hit) ++through;
                if (over > 0.2f && hit) ++blind;
            }
        }
        Check(through == 0 && wrong == 0 && blind == 0, "TIRS ET BRETELLES", "%s : %d tirs en travers, %d passent dans la rampe (a=%.0f), %d arretes par rien, sur la rampe %d paires dont %d cachees par le sommet, %d cachees a tort", DmCityLabel(city), shots, through, firstA, wrong, pairs, crest, blind);

        int kick = 0;
        for (const auto& rm : a.GetRamps()) {
            if (!rm.isJump || rm.startPos.y > 1.0f) continue;
            for (float t = 0.5f; t < 0.98f; t += 0.02f) {
                const Vector3 q = Vector3Lerp(rm.startPos, rm.endPos, t);
                if (q.y > 1.3f && !a.RaycastLOS(a.ToWorld(q.x, q.z - rm.halfWidth - 1.0f, 1.2f), a.ToWorld(q.x, q.z + rm.halfWidth + 1.0f, 1.2f), hd, hb)) ++kick;
            }
        }
        int open = 0, shut = 0, named = 0, count = 0;
        for (auto& b : a.GetBuildings()) b.state = CityBuildingState::Rubble;
        for (const auto& b : a.GetBuildings()) {
            const Vector2 pc = a.ToPlan(b.center.x, b.center.z);
            if (std::min(b.halfW, b.halfD) < 5.0f || OnRingDeck(pc.x, pc.y, 40.0f)) continue;
            ++count;
            auto at = [&](float x, float z, float up) { const Vector3 w = b.PointToWorld(x, 0.0f, z); return Vector3{ w.x, a.TerrainY(w.x, w.z) + up, w.z }; };
            const Vector3 top = at(0, 0, kDM.rubbleHeight + 1.4f);
            for (int k = 0; k < 2; ++k) {
                const float x = k ? b.halfW : 0.0f, z = k ? 0.0f : b.halfD;
                const Vector3 p = at(-x, -z, 1.2f), q = at(x, z, 1.2f);
                if (std::fabs(p.y - q.y) < 1.5f) { if (!a.RaycastLOS(p, q, hd, hb)) ++open; if (hb >= 0) ++named; }
                if (std::max(x, z) < 14.0f && a.RaycastLOS(top, at(0.9f * x, 0.9f * z, 1.2f), hd, hb)) ++shut;
            }
        }
        Check(kick == 0 && open == 0 && named == 0 && shut * 20 < count, "TIRS ET RUINES", "%s : %d ruines, %d laissent passer un tir a 1,2 m, %d vues bouchees depuis le sommet, tremplins traverses=%d", DmCityLabel(city), count, open, shut, kick);
    }
    { // Bots never fire at a wall that hides somebody
        Rig r;
        r.dm.ClearTrafficForTest();
        int tried = 0, before = 0, after = 0;
        for (const auto& b : r.arena.GetBuildings()) {
            const Vector3 from = b.PointToWorld(0.0f, 0.0f, b.halfD + 25.0f), behind = b.PointToWorld(0.0f, 0.0f, -b.halfD - 8.0f);
            if (!r.arena.InsideArena(from, 10.0f) || !r.arena.InsideArena(behind, 10.0f)) continue;
            for (int i = 1; i < 6; ++i) r.Place(i, r.arena.ToWorld(-480.0f, -480.0f), 0.0f);
            r.Place(0, from, std::atan2(b.center.x - from.x, b.center.z - from.z));
            if (r.dm.PickWallForTest(0, r.arena) != b.id) continue;
            ++tried; ++before;
            r.Place(1, behind, 0.0f);
            after += r.dm.PickWallForTest(0, r.arena) == b.id;
        }
        Check(tried > 20 && after == 0, "IA ET FACADES", "%d facades visees sans personne derriere, %d avec un adversaire derriere", before, after);
    }
}

// Orbital strike: a convoy or a golden tanker every two minutes, whatever the draw
void TestCarriers() {
    int wrongCount = 0, convoys = 0, tankers = 0;
    for (uint32_t s = 1; s <= 8; ++s) {
        Rig r;
        r.set.dmMatchSeed = s * 7919u;
        r.Reset();
        int  came = 0;
        bool was = false;
        for (int i = 0; i < 290 * 120; ++i) {
            r.dm.Step(kDt, r.arena, ControlInput{}, r.set);
            const DmTrafficUnit* c = r.dm.GetCarrier();
            if (c && !was) { ++came; (c->isTanker ? tankers : convoys) += 1; }
            was = c != nullptr;
        }
        wrongCount += came != 2;
    }
    Check(wrongCount == 0 && convoys > 2 && tankers > 2, "PORTEUR", "8 parties de 5 min : %d sans deux passages, convois=%d, citernes en or=%d", wrongCount, convoys, tankers);

    Rig r;
    auto rounds = [&](bool gold, Vector3& died) {
        r.arena.ResetDynamicState(); r.Reset();
        if (gold) r.dm.StartEventForTest(DmCityEvent::StrikeTanker, r.arena); else r.dm.SpawnTankerForTest(r.arena);
        int n = 0;
        while ((gold ? r.dm.GetCarrier() != nullptr : r.dm.IsTankerActive()) && n < 50) { died = gold ? r.dm.GetCarrier()->pos : r.dm.GetTankerPos(); r.dm.SplashForTest(died, 5.0f, 0.0f, 25.0f, 0, r.arena); ++n; }
        return n;
    };
    Vector3 died{};
    const int plain = rounds(false, died), gold = rounds(true, died);
    const bool loot = r.dm.IsOrbitalDropActive() && r.dm.GetOrbitalWeapon() == DmWeaponKind::OrbitalStrike && Vector3Distance(r.dm.GetOrbitalDropPos(), died) < 0.1f;
    r.Run(kDM.collapseDur + 4.0f); // Whatever falls around, the weapon can still be taken
    r.Car(2).alive = true;
    r.Place(2, r.dm.GetOrbitalDropPos(), 0.0f);
    r.Run(0.05f);
    const bool taken = r.Car(2).secondaryWeapon == DmWeaponKind::OrbitalStrike;
    r.Reset();
    r.dm.SpawnTankerForTest(r.arena);
    r.dm.StartEventForTest(DmCityEvent::StrikeTanker, r.arena);
    const bool both = r.dm.IsTankerActive() && r.dm.GetCarrier();
    Check(gold == 2 * plain && loot && taken && both, "CITERNE EN OR", "%d impacts contre %d pour l'ordinaire, frappe a terre=%d, ramassee=%d, les deux citernes ensemble=%d", gold, plain, loot, taken, both);
}

// Orbital strike, hot potato, black hole and ghost, rules on one machine
void TestRareWeapons() {
    Rig r;
    { // Circles: number, places, delays, damage and kills
        int zones = 0, tight = 0, far = 0, nearCars = 0, strikes = 0, falls = 0;
        for (int k = 0; k < 6; ++k) {
            r.arena.ResetDynamicState(); r.set.dmMatchSeed = 100u + static_cast<uint32_t>(k); r.Reset();
            for (auto& c : r.dm.GetCarsMutable()) r.Place(c.id, r.arena.ToWorld(-420.0f + 120.0f * static_cast<float>(c.id % 8), -300.0f + 120.0f * static_cast<float>(c.id / 2)), 0.0f);
            r.dm.StartStrikeForTest(0, r.arena);
            const auto all = r.dm.GetStrike();
            ++strikes; zones += static_cast<int>(all.size());
            for (size_t a = 0; a < all.size(); ++a) {
                if (all[a].at < kDM.strikeWarnSec - 0.001f || all[a].at > kDM.strikeWarnSec + kDM.strikeSpreadSec + 0.001f) ++tight;
                if (!r.arena.InsideArena(all[a].pos) || std::fabs(r.arena.RelativeY(all[a].pos)) > 0.1f) ++far;
                for (size_t b = 0; b < a; ++b) if (std::hypot(all[a].pos.x - all[b].pos.x, all[a].pos.z - all[b].pos.z) < 2.0f * kDM.strikeRadius) ++tight;
                float d = 1e9f;
                for (const auto& c : r.dm.GetCars()) if (c.id != 0) d = std::min(d, std::hypot(c.pos.x - all[a].pos.x, c.pos.z - all[a].pos.z));
                nearCars += d < kDM.strikeAround + 1.0f;
            }
            int before = 0;
            for (const auto& b : r.arena.GetBuildings()) before += b.state != CityBuildingState::Intact;
            r.dm.ClearTrafficForTest();
            r.Run(kDM.strikeWarnSec + kDM.strikeSpreadSec + 0.2f);
            int down = 0;
            for (const auto& b : r.arena.GetBuildings()) down += b.state != CityBuildingState::Intact;
            falls = std::max(falls, down - before);
        }
        Check(zones == strikes * kDM.strikeZones && tight == 0 && far == 0 && nearCars >= strikes * 5, "FRAPPE ORBITALE", "%d frappes, %d cercles, 0 superpose, %d pres d'un adversaire, premier impact a %.1f s", strikes, zones, nearCars, kDM.strikeWarnSec);
        TraceLog(LOG_INFO, "[DEATHMATCH-TEST] FRAPPE: au plus %d immeubles touches par frappe, reactions en chaine comprises", falls);
    }
    { // Whole damage inside, nothing outside, tunnels protect, kills to the shooter
        r.arena.ResetDynamicState(); r.set.dmMatchSeed = 7u; r.Reset(); r.dm.ClearTrafficForTest();
        r.dm.StartStrikeForTest(0, r.arena);
        auto z = r.dm.GetStrike();
        std::sort(z.begin(), z.end(), [](const DmStrikeZone& a, const DmStrikeZone& b) { return a.at < b.at; });
        const float R = kDM.strikeRadius;
        for (auto& c : r.dm.GetCarsMutable()) { c.alive = c.id < 5; c.respawnTimer = 99.0f; c.archetype = DmArchetype::ArmoredMuscle; c.maxHp = c.hp = 100.0f; }
        auto hold = [&](int id, Vector3 p) { DmCar& c = r.Car(id); if (c.alive) { r.Place(id, p, 0.0f); c.vel = { 0, 0, 0 }; c.impulse = { 0, 0, 0 }; } };
        r.Car(2).maxHp = r.Car(2).hp = 160.0f;
        const int kills = r.Car(0).kills;
        bool early = false;
        float in = 0.0f;
        const bool warned = r.dm.InStrikeZone(r.arena, z[0].pos, 0.0f, &in);
        // Only the damage rule is looked at: everybody is held in place
        for (float t = 0.0f; t < z[2].at + 0.05f; t += kDt) {
            hold(0, r.arena.ToWorld(-420.0f, -420.0f, kDM.tunnelY)); hold(1, { z[0].pos.x + R * 0.8f, z[0].pos.y, z[0].pos.z });
            hold(2, z[1].pos); hold(3, { z[2].pos.x + R + 1.0f, z[2].pos.y, z[2].pos.z }); hold(4, { z[1].pos.x, z[1].pos.y - 7.5f, z[1].pos.z });
            r.dm.StepRareForTest(r.arena, kDt);
            if (t < z[0].at - 0.05f && !r.Car(1).alive) early = true;
        }
        Check(warned && std::fabs(in - kDM.strikeWarnSec) < 0.05f && !early && !r.Car(1).alive && std::fabs(r.Car(2).hp - 10.0f) < 0.5f && r.Car(2).alive && r.Car(3).hp == r.Car(3).maxHp && r.Car(4).hp == r.Car(4).maxHp && r.Car(0).kills == kills + 1,
              "FRAPPE ORBITALE", "150 dans le cercle (100 PV detruit, 160 PV garde %.0f), rien a 1 m dehors, rien en tunnel, kill au tireur", r.Car(2).hp);
    }
    { // The convoy carries it, and it falls with the car that had it
        r.arena.ResetDynamicState(); r.Reset();
        DmCar& a = r.Car(0);
        const Vector3 at = r.arena.ToWorld(-60.0f, -60.0f);
        r.dm.StartEventForTest(DmCityEvent::Convoy, r.arena);
        auto& tr = const_cast<std::vector<DmTrafficUnit>&>(r.dm.GetTraffic());
        for (auto& u : tr) if (u.convoy == 2) u.pos = at;
        r.dm.SplashForTest({ at.x, at.y + 1.0f, at.z }, 6.0f, 0.0f, 0.0f, 0, r.arena);
        for (int k = 0; k < 8 && r.dm.GetConvoyTruck(); ++k) r.dm.SplashForTest({ at.x, at.y + 1.0f, at.z }, 6.0f, 0.0f, 900.0f, 0, r.arena);
        const bool loot = r.dm.IsOrbitalDropActive() && r.dm.GetOrbitalWeapon() == DmWeaponKind::OrbitalStrike;
        r.Place(0, r.dm.GetOrbitalDropPos(), 0.0f); a.hp = a.maxHp;
        r.Run(0.1f);
        const bool got = a.secondaryWeapon == DmWeaponKind::OrbitalStrike && a.secondaryAmmo == 1;
        r.dm.ApplyDamageToCar(a, 9999.0f, 1, DmWeaponKind::Rockets, r.arena, { 0, 0, 1 });
        bool left = false;
        for (const auto& o : r.dm.GetWreckOrbs()) left = left || (o.weapon == DmWeaponKind::OrbitalStrike && o.ammo == 1);
        r.arena.ResetDynamicState(); r.Reset();
        r.dm.StartEventForTest(DmCityEvent::OrbitalDrop, r.arena);
        Check(loot && got && left && r.dm.GetOrbitalWeapon() == DmWeaponKind::SuperOrbital, "FRAPPE ORBITALE", "portee par le convoi, ramassee, laissee par l'epave ; le largage donne toujours le mortier");
        uint32_t s = 4711u; int n[kDmWeaponKindCount]{};
        for (int k = 0; k < 20000; ++k) ++n[static_cast<int>(r.dm.RollPadForTest(s))];
        Check(n[6] == 0 && n[8] == 0 && n[0] == 0 && n[9] > 600 && n[9] < 1000 && n[10] > 420 && n[10] < 780 && n[11] > 420 && n[11] < 780, "BORNES", "patate %.1f %%, trou noir %.1f %%, fantome %.1f %%, aucune super-arme", n[9] / 200.0f, n[10] / 200.0f, n[11] / 200.0f);
    }
    { // Hot potato: thrown, handed over, blows up
        r.arena.ResetDynamicState(); r.Reset(); r.dm.ClearTrafficForTest();
        for (auto& c : r.dm.GetCarsMutable()) if (c.id > 2) { c.alive = false; c.respawnTimer = 99.0f; }
        const Vector3 o = r.arena.ToWorld(-60.0f, -170.0f);
        r.Place(0, o, 0.0f); r.Place(1, { o.x, o.y, o.z + 25.0f }, 0.0f); r.Place(2, { o.x, o.y, o.z + 70.0f }, 0.0f);
        DmCar& a = r.Car(0);
        a.secondaryWeapon = DmWeaponKind::HotPotato; a.secondaryAmmo = 1; a.secondaryCd = 0.0f; a.aimbotHasTarget = false;
        r.dm.FireSecondary(a, r.arena);
        const bool stuck = r.Car(1).potatoTimer > kDM.potatoSec - 0.1f && a.secondaryAmmo == 0;
        r.Run(1.2f);
        r.Place(1, { o.x, o.y, o.z + 66.0f }, 0.0f);
        r.Run(0.1f);
        const bool passed = r.Car(2).potatoTimer > 5.0f && r.Car(1).potatoTimer <= 0.0f;
        r.Run(0.5f);
        const bool rest = r.Car(2).potatoTimer > 0.0f; // Not back at once
        r.Place(1, { o.x, o.y, o.z + 25.0f }, 0.0f);
        const int kills = a.kills;
        r.Run(8.0f);
        const bool boom = r.Car(2).deaths == 1 && a.kills == kills + 1 && r.Car(1).deaths == 0;
        // Back on the one who threw it: no kill for anybody
        r.Place(0, o, 0.0f); a.hp = a.maxHp; const int d0 = a.deaths, k0 = a.kills, s1 = r.Car(1).kills;
        r.dm.GivePotatoForTest(0, 0, 0.2f);
        r.Run(0.4f);
        Check(stuck && passed && rest && boom && a.deaths == d0 + 1 && a.kills == k0 && r.Car(1).kills == s1, "PATATE CHAUDE", "collee, refilee au contact, kill au lanceur ; revenue sur lui, elle ne rapporte rien");
        for (int k = 1; k < 3; ++k) r.Place(k, { o.x, o.y, o.z + 400.0f }, 0.0f);
        r.Run(kDM.respawnDelay + 0.2f); r.Place(0, o, 0.0f);
        a.secondaryWeapon = DmWeaponKind::HotPotato; a.secondaryAmmo = 1; a.secondaryCd = 0.0f;
        for (int k = 1; k < 3; ++k) r.Place(k, { o.x, o.y, o.z + 400.0f }, 0.0f);
        r.dm.FireSecondary(a, r.arena);
        Check(a.secondaryAmmo == 1, "PATATE CHAUDE", "personne a portee : elle est gardee");
    }
    { // Black hole
        r.arena.ResetDynamicState(); r.Reset(); r.dm.ClearTrafficForTest();
        for (auto& c : r.dm.GetCarsMutable()) if (c.id > 3) { c.alive = false; c.respawnTimer = 99.0f; }
        const Vector3 o = r.arena.ToWorld(-60.0f, -120.0f);
        for (int k = 0; k < 4; ++k) r.Car(k).maxHp = r.Car(k).hp = 100.0f;
        r.Place(0, { o.x, o.y, o.z - 24.0f }, 0.0f); r.Place(1, { o.x, o.y, o.z + 18.0f }, 0.0f); r.Place(2, { o.x + 4.0f, o.y, o.z - 10.0f }, 0.0f); r.Place(3, { o.x, o.y, o.z + 45.0f }, 0.0f);
        const int kills = r.Car(0).kills;
        r.dm.OpenVortexForTest(0, o);
        r.Run(kDM.vortexSec - 0.2f);
        const float d1 = std::hypot(r.Car(1).pos.x - o.x, r.Car(1).pos.z - o.z), d2 = std::hypot(r.Car(2).pos.x - o.x, r.Car(2).pos.z - o.z);
        const float d3 = std::fabs(r.Car(3).pos.z - o.z - 45.0f), d0 = std::fabs(r.Car(0).pos.z - o.z + 24.0f);
        r.Run(0.4f);
        Check(d1 < 10.0f && d2 < 10.0f && d3 < 0.5f && d0 < 0.5f && r.Car(0).kills >= kills + 1 && r.dm.GetVortices().empty() && r.Car(0).alive && r.Car(3).hp == 100.0f, "TROU NOIR", "18 m -> %.1f m et 11 m -> %.1f m du centre, lanceur epargne, rien a 45 m, %d kill(s)", d1, d2, r.Car(0).kills - kills);
        // At full speed the pull can be escaped from the rim
        r.arena.ResetDynamicState(); r.Reset(); r.dm.ClearTrafficForTest();
        for (auto& c : r.dm.GetCarsMutable()) if (c.id > 1) { c.alive = false; c.respawnTimer = 99.0f; }
        r.Place(0, { o.x, o.y, o.z - 60.0f }, 0.0f); r.Place(1, { o.x, o.y, o.z + 14.0f }, 0.0f);
        r.Car(1).forwardSpeed = 40.0f; r.Car(1).nitro = 1.0f;
        r.dm.OpenVortexForTest(0, o);
        ControlInput go{}; go.throttle = 1.0f; go.nitro = true;
        for (int k = 0; k < static_cast<int>((kDM.vortexSec + 0.1f) / kDt); ++k) { r.dm.UpdateCarForTest(1, go, r.arena, kDt); r.dm.StepRareForTest(r.arena, kDt); }
        Check(r.Car(1).alive && r.Car(1).hp == r.Car(1).maxHp, "TROU NOIR", "lance a pleine vitesse, on s'en echappe (%.0f m)", r.Car(1).pos.z - o.z);
    }
    { // Ghost
        r.arena.ResetDynamicState(); r.Reset(); r.dm.ClearTrafficForTest();
        const Vector3 o = r.arena.ToWorld(-60.0f, -170.0f);
        for (auto& c : r.dm.GetCarsMutable()) if (c.id > 1) { c.alive = false; c.respawnTimer = 99.0f; }
        r.Place(0, o, 0.0f); r.Place(1, { o.x, o.y, o.z + 40.0f }, 0.0f);
        DmCar& a = r.Car(0); DmCar& g = r.Car(1);
        Vector3 at{};
        const bool seen = r.dm.FindSemiAimbotTarget(a, r.arena, 100.0f, 0.9f, at) == 1;
        a.secondaryWeapon = DmWeaponKind::HomingMissiles; a.secondaryAmmo = 2;
        r.Run(2.0f);
        const bool locked = a.missileLockProg >= 0.99f;
        g.secondaryWeapon = DmWeaponKind::Ghost; g.secondaryAmmo = 1; g.secondaryCd = 0.0f;
        r.dm.FireSecondary(g, r.arena);
        r.Run(0.1f);
        const bool hidden = g.ghostTimer > 7.0f && a.missileLockProg < 0.5f && a.missileLockId != 1 && r.dm.FindSemiAimbotTarget(a, r.arena, 100.0f, 0.9f, at) < 0;
        g.gatlingCooldown = 0.0f;
        r.dm.FireGatling(g, r.arena);
        const bool back = g.ghostTimer <= 0.0f;
        g.secondaryWeapon = DmWeaponKind::Ghost; g.secondaryAmmo = 1; g.secondaryCd = 0.0f;
        r.dm.FireSecondary(g, r.arena);
        r.Run(kDM.ghostSec - 0.2f);
        const bool still = g.ghostTimer > 0.0f;
        r.Run(0.4f);
        Check(seen && locked && hidden && back && still && g.ghostTimer <= 0.0f, "FANTOME", "ni visee ni verrouillage pendant 8 s, visible au premier tir");
    }
    { // Bots leave the circles, and hand the bomb over
        int in[3]{}, dead[3]{}, all[3]{}, passes = 0, bombs = 0;
        for (int diff = 0; diff < 3; ++diff) for (int k = 0; k < 36; ++k) {
            CityArena& a = r.arena; a.ResetDynamicState();
            Settings s = TestSettings(12); s.dmMatchSeed = 900u + static_cast<uint32_t>(k); s.difficulty = static_cast<decltype(s.difficulty)>(diff);
            DeathmatchWorld w; w.SetupMatch(a, s, true);
            for (int i = 0; i < 600; ++i) w.Step(kDt, a, ControlInput{}, s);
            w.StartStrikeForTest(-1, a);
            std::vector<int> was;
            for (const auto& c : w.GetCars()) if (c.alive && w.InStrikeZone(a, c.pos)) was.push_back(c.id);
            in[diff] += static_cast<int>(was.size());
            std::vector<bool> hit(w.GetCars().size(), false);
            auto prev = w.GetStrike();
            for (int i = 0; i < 520; ++i) {
                w.Step(kDt, a, ControlInput{}, s);
                const auto now = w.GetStrike();
                for (size_t q = 0; q < now.size() && q < prev.size(); ++q) if (now[q].done && !prev[q].done)
                    for (int id : was) if (std::hypot(w.GetCars()[static_cast<size_t>(id)].pos.x - now[q].pos.x, w.GetCars()[static_cast<size_t>(id)].pos.z - now[q].pos.z) <= kDM.strikeRadius && a.RelativeY(w.GetCars()[static_cast<size_t>(id)].pos) > -3.0f) hit[static_cast<size_t>(id)] = true;
                for (size_t q = 0; q < now.size() && q < prev.size(); ++q) if (now[q].done && !prev[q].done) for (const auto& c : w.GetCars()) all[diff] += std::hypot(c.pos.x - now[q].pos.x, c.pos.z - now[q].pos.z) <= kDM.strikeRadius && a.RelativeY(c.pos) > -3.0f && (c.alive || c.respawnTimer > kDM.respawnDelay - 0.1f);
                prev = now;
            }
            for (int id : was) dead[diff] += hit[static_cast<size_t>(id)];
            if (k < 4) for (const auto& c : w.GetCars()) if (c.alive && c.potatoTimer <= 0.0f) {
                const int id = c.id; ++bombs;
                w.GivePotatoForTest(id, (id + 1) % 12, kDM.potatoSec);
                for (int i = 0; i < 960; ++i) { w.Step(kDt, a, ControlInput{}, s); if (w.GetCars()[static_cast<size_t>(id)].potatoTimer <= 0.0f) { for (const auto& o : w.GetCars()) if (o.potatoTimer > 0.0f) { ++passes; break; } break; } }
                break;
            }
        }
        Check(in[0] + in[1] + in[2] >= 36 && (dead[0] + dead[1] + dead[2]) * 2 <= in[0] + in[1] + in[2] && all[0] >= 18 && all[0] <= 108 && all[2] >= 6 && passes * 3 >= bombs, "BOTS", "pris dans un cercle et touches : facile %d/%d, normal %d/%d, difficile %d/%d ; voitures touchees en 36 frappes : facile %d, normal %d, difficile %d ; bombe refilee %d fois sur %d", dead[0], in[0], dead[1], in[1], dead[2], in[2], all[0], all[1], all[2], passes, bombs);
    }
}

// Orbital mortar: targets, damage, ways out, then whole matches of bots
void TestMortar() {
    Rig r;
    auto clear = [&] {
        r.arena.ResetDynamicState(); r.Reset(); r.dm.ClearTrafficForTest();
        for (auto& c : r.dm.GetCarsMutable()) { c.alive = c.id == 0; c.respawnTimer = 999.0f; }
    };
    const Vector3 o = r.arena.ToWorld(-60.0f, -170.0f);
    auto put = [&](int id, float dz) { DmCar& c = r.Car(id); r.Place(id, { o.x, r.arena.TerrainY(o.x, o.z + dz), o.z + dz }, 0.0f); c.alive = true; c.hp = c.maxHp; c.respawnTimer = 0.0f; c.flaresCooldown = 0.0f; };
    auto arm = [&] { DmCar& c = r.Car(0); c.secondaryWeapon = DmWeaponKind::SuperOrbital; c.secondaryAmmo = 1; c.secondaryCd = 0.0f; };
    const float whole = kDM.mortarRiseSec + kDM.mortarFollowSec + kDM.mortarFrozenSec;
    { // Three cars seen, one hidden, one just back, one too far
        clear();
        put(0, 0.0f); put(1, 60.0f); put(2, 110.0f); put(3, 160.0f); put(4, 30.0f); put(5, 275.0f);
        r.Car(4).ghostTimer = 60.0f;
        arm();
        r.dm.FireSecondary(r.Car(0), r.arena);
        int got[6]{}, shots = 0;
        float first = 0.0f, last = 0.0f;
        size_t before = 0;
        std::vector<int> seen;
        for (float t = 0.0f; t < whole + 2.0f; t += kDt) {
            r.dm.Step(kDt, r.arena, ControlInput{}, r.set);
            for (const auto& pr : r.dm.GetProjectiles()) if (pr.picked && std::find(seen.begin(), seen.end(), pr.shell) == seen.end()) { seen.push_back(pr.shell); if (pr.targetCarId >= 0) ++got[pr.targetCarId]; }
            const size_t now = r.dm.GetProjectiles().size();
            if (now > before) { ++shots; if (shots == 1) first = t; last = t; }
            before = now;
        }
        Check(shots == 6 && std::fabs(last - first - 5.0f * kDM.mortarInterval) < 0.05f && got[1] == 2 && got[2] == 2 && got[3] == 2 && !r.Car(1).alive && !r.Car(2).alive && !r.Car(3).alive && r.Car(0).kills == 3 && r.Car(4).hp == r.Car(4).maxHp && r.Car(5).hp == r.Car(5).maxHp && r.Car(0).hp == r.Car(0).maxHp,
              "MORTIER", "%d obus en %.2f s, cibles %d %d %d, fantome %d, trop loin %d, %d kills", shots, last - first, got[1], got[2], got[3], got[4], got[5], r.Car(0).kills);
    }
    { // Nobody around, or under the ground: kept
        clear();
        put(0, 0.0f); put(5, 275.0f); arm();
        r.dm.FireSecondary(r.Car(0), r.arena);
        const bool far = r.Car(0).secondaryAmmo == 1 && r.Car(0).mortarLeft == 0;
        put(1, 60.0f);
        r.Place(0, r.arena.ToWorld(0.0f, -100.0f, kDM.tunnelY), 0.0f); r.Car(0).secondaryCd = 0.0f;
        r.dm.FireSecondary(r.Car(0), r.arena);
        Check(far && r.Car(0).secondaryAmmo == 1 && r.Car(0).mortarLeft == 0, "MORTIER", "garde quand personne n'est a portee, et sous terre");
    }
    // One car after which the six shells go: what saves it
    auto chase = [&](float speed, float brakeAt, float flaresAt, float aside, DmArchetype arch) {
        clear();
        put(0, 0.0f); put(1, 20.0f);
        DmCar& c = r.Car(1);
        c.archetype = arch; c.maxHp = c.hp = kDM.archetypes[static_cast<int>(arch)].maxHp;
        r.dm.StartMortarForTest(0);
        r.Car(0).mortarLeft = 1; // A single shell
        float z = 20.0f, v = speed;
        bool  pressed = false;
        for (float t = 0.0f; t < whole + 0.1f; t += kDt) {
            if (brakeAt >= 0.0f && t > whole - brakeAt) v = std::max(0.0f, v - 32.0f * kDt);
            z += v * kDt;
            const float off = t > whole - 0.1f ? aside : 0.0f;
            if (c.alive) { c.pos = { o.x + off, r.arena.TerrainY(o.x, o.z + z), o.z + z }; c.vel = { 0.0f, 0.0f, v }; c.impulse = { 0, 0, 0 }; }
            if (flaresAt >= 0.0f && !pressed && t > whole - flaresAt) { pressed = true; r.dm.DeployFlares(c); }
            r.dm.StepProjectilesForTest(r.arena, kDt);
            if (t < 0.02f) r.dm.UpdateCarForTest(0, ControlInput{}, r.arena, kDt); // Fires it
        }
        return c.alive ? c.maxHp - c.hp : 9999.0f;
    };
    const float straight = chase(40.0f, -1.0f, -1.0f, 0.0f, DmArchetype::Juggernaut), brakes = chase(40.0f, 0.65f, -1.0f, 0.0f, DmArchetype::Interceptor);
    const float flares = chase(25.0f, -1.0f, 0.5f, 0.0f, DmArchetype::Interceptor), late = chase(0.0f, -1.0f, 0.15f, 0.0f, DmArchetype::Interceptor);
    const float near = chase(0.0f, -1.0f, -1.0f, 7.5f, DmArchetype::Juggernaut), out = chase(0.0f, -1.0f, -1.0f, 11.0f, DmArchetype::Juggernaut);
    Check(straight > 9000.0f && brakes < 65.0f && flares == 0.0f && late < 1.0f && near > 25.0f && near < 55.0f && out == 0.0f && r.Car(0).hp == r.Car(0).maxHp, "MORTIER",
          "tout droit : Juggernaut detruit ; freinage a fond : -%.0f PV ; leurres : -%.0f, au dernier moment -%.0f ; a 7,5 m : -%.0f ; a 11 m : -%.0f ; rien au tireur", brakes, flares, late, near, out);
    { // Matches of bots: shells stopped by a tower, cars destroyed by a salvo
        constexpr int kRuns = 14;
        std::atomic<int> shells{ 0 }, tower{ 0 }, kills[3]{}, salvos[3]{};
        auto work = [&](int diff) {
            CityArena a;
            for (int k = 0; k < kRuns; ++k) {
                Settings s = TestSettings(12); s.dmMatchSeed = 500u + static_cast<uint32_t>(k); s.difficulty = static_cast<decltype(s.difficulty)>(diff);
                if (k % 5 == 0) a.BuildCPUOnly(2077u + static_cast<uint32_t>(k), static_cast<DmCity>((k / 5 + diff) % kDmCityCount)); else a.ResetDynamicState();
                DeathmatchWorld w; w.SetupMatch(a, s, true);
                for (int i = 0; i < 720; ++i) w.Step(kDt, a, ControlInput{}, s);
                int by = -1;
                for (const auto& c : w.GetCars()) if (c.alive && a.RelativeY(c.pos) > -3.0f && w.PickMortarForTest(c.id, a) >= 0) { by = c.id; break; }
                if (by < 0) continue;
                w.StartMortarForTest(by); ++salvos[diff];
                std::vector<DmProjectile> prev;
                std::vector<bool> alive;
                for (const auto& c : w.GetCars()) alive.push_back(c.alive);
                for (int i = 0; i < 480; ++i) {
                    w.Step(kDt, a, ControlInput{}, s);
                    for (const auto& p : prev) {
                        bool still = false;
                        for (const auto& q : w.GetProjectiles()) still = still || q.id == p.id;
                        if (still) continue;
                        ++shells;
                        if (Vector3Distance(p.pos, p.goal) > 8.0f) ++tower;

                        for (const auto& c : w.GetCars()) if (alive[static_cast<size_t>(c.id)] && !c.alive && c.id != by && std::hypot(c.pos.x - p.goal.x, c.pos.z - p.goal.z) < kDM.mortarSplashRadius + 2.0f) ++kills[diff];
                    }
                    prev.clear();
                    for (const auto& q : w.GetProjectiles()) if (q.shell >= 0 && q.picked) prev.push_back(q);
                    for (const auto& c : w.GetCars()) alive[static_cast<size_t>(c.id)] = c.alive;
                }
            }
        };
        std::vector<std::thread> th;
        for (int d = 0; d < 3; ++d) th.emplace_back(work, d);
        for (auto& t : th) t.join();
        const float per[3] = { static_cast<float>(kills[0]) / std::max(1, salvos[0].load()), static_cast<float>(kills[1]) / std::max(1, salvos[1].load()), static_cast<float>(kills[2]) / std::max(1, salvos[2].load()) };
        Check(shells >= 200 && tower * 4 < shells && per[0] > 0.5f && per[0] < 5.0f && per[2] > 0.3f, "MORTIER", "%d obus de bots, %d arretes par un immeuble ; voitures detruites par salve : facile %.1f, normal %.1f, difficile %.1f", shells.load(), tower.load(), per[0], per[1], per[2]);
    }
}

// Same weapons on two machines
void TestRareOnline() {
    const uint32_t openSeed = OpenStreetSeed(DmCity::HongKong);
    CityArena ha, ca;
    ha.BuildCPUOnly(openSeed, DmCity::HongKong); ca.BuildCPUOnly(openSeed, DmCity::HongKong);
    Settings set = TestSettings(6);
    set.dmCitySeed = openSeed;
    std::vector<NetLobbyPlayer> lp(2);
    for (int i = 0; i < 2; ++i) { auto& l = lp[static_cast<size_t>(i)]; l.slot = i; l.connected = true; l.isHost = i == 0; std::snprintf(l.name, sizeof(l.name), i == 0 ? "HOTE" : "CLIENT"); }
    DeathmatchWorld host, client;
    host.SetupMultiplayerMatch(ha, set, 0, lp, true);
    client.SetupMultiplayerMatch(ca, set, 1, lp, false);
    int tick = 0;
    auto run = [&](int steps) {
        std::vector<NetDmEventPacket> evs; std::vector<NetDmFirePacket> up, down;
        for (int i = 0; i < steps; ++i, ++tick) {
            host.Step(kDt, ha, ControlInput{}, set); client.Step(kDt, ca, ControlInput{}, set);
            evs.clear(); up.clear(); down.clear();
            client.ConsumeOutgoingDmFires(up);
            for (const auto& f : up) host.ApplyRemoteDmFire(f, ha);
            host.ConsumeOutgoingDmFires(down); host.ConsumeOutgoingDmEvents(evs);
            for (const auto& f : down) client.ApplyRemoteDmFire(f, ca);
            for (const auto& e : evs) client.ApplyHostDmEvent(e, ca);
            if (tick % 4 != 0) continue;
            host.ApplyRemoteCarPacket(client.BuildCarPacket(1));
            for (int c = 0; c < static_cast<int>(host.GetCars().size()); ++c) if (c != 1) client.ApplyRemoteCarPacket(host.BuildCarPacket(c));
        }
    };
    auto both = [&](auto f) { f(host); f(client); };
    host.ClearTrafficForTest(); client.ClearTrafficForTest();
    both([&](DeathmatchWorld& w) { for (auto& c : w.GetCarsMutable()) if (c.id > 2) { c.alive = false; c.respawnTimer = 999.0f; } });
    auto put = [&](int id, Vector3 p) { both([&](DeathmatchWorld& w) { w.PlaceForTest(id, p, 0.0f); DmCar& c = w.GetCarsMutable()[static_cast<size_t>(id)]; c.alive = true; c.hp = c.maxHp; c.invulnTimer = 0.0f; c.potatoTimer = 0.0f; c.netHasTarget = false; if (id == 2) c.empTimer = 60.0f; }); };
    auto arm = [&](int id, DmWeaponKind k) { both([&](DeathmatchWorld& w) { DmCar& c = w.GetCarsMutable()[static_cast<size_t>(id)]; c.secondaryWeapon = k; c.secondaryAmmo = 1; c.secondaryCd = 0.0f; }); };
    const Vector3 o = ha.ToWorld(-60.0f, -170.0f);
    run(30);
    // Strike fired by the client: same circles at the same moment
    put(0, o); put(1, { o.x, ha.TerrainY(o.x, o.z + 30.0f), o.z + 30.0f });
    arm(1, DmWeaponKind::OrbitalStrike);
    client.FireSecondary(client.GetPlayerMutable(), ca, true);
    run(3);
    const auto a = host.GetStrike(), b = client.GetStrike();
    float err = 0.0f;
    bool  same = a.size() == b.size() && a.size() == static_cast<size_t>(kDM.strikeZones);
    for (size_t i = 0; same && i < a.size(); ++i) err = std::max({ err, Vector3Distance(a[i].pos, b[i].pos), std::fabs(a[i].at - b[i].at) });
    const float late = std::fabs(host.GetStrikeTime() - client.GetStrikeTime());
    run(800);
    bool ruins = true;
    int  down = 0;
    for (size_t i = 0; i < ha.GetBuildings().size(); ++i) { const bool h = ha.GetBuildings()[i].state != CityBuildingState::Intact, c = ca.GetBuildings()[i].state != CityBuildingState::Intact; ruins = ruins && h == c; down += h; }
    Check(same && err < 0.002f && late < 0.05f && ruins && host.GetStrike().empty() && client.GetStrike().empty() && client.GetPlayer().secondaryAmmo == 0, "FRAPPE EN LIGNE", "tiree par le client : %d cercles identiques, decalage %.3f s, memes %d immeubles tombes", static_cast<int>(a.size()), late, down);
    // Mortar fired by the client: same shells on the same places, then the flares of the host
    both([&](DeathmatchWorld& w) { w.GetCarsMutable()[2].alive = false; w.GetCarsMutable()[2].respawnTimer = 999.0f; });
    put(0, o); put(1, { o.x, ha.TerrainY(o.x, o.z + 60.0f), o.z + 60.0f });
    run(12);
    arm(1, DmWeaponKind::SuperOrbital);
    client.FireSecondary(client.GetPlayerMutable(), ca, true);
    float gap = 0.0f, lag = 0.0f;
    int   pairs = 0, fell = 0, lost = 0;
    bool  used = false;
    std::vector<int> was6;
    for (int i = 0; i < 520; ++i) {
        run(1);
        host.GetPlayerMutable().hp = host.GetPlayer().maxHp; // Only the places are looked at
        std::vector<int> now6;
        for (const auto& h : host.GetProjectiles()) {
            if (h.frozen) now6.push_back(h.shell);
            for (const auto& c : client.GetProjectiles()) if (h.shell >= 0 && h.shell == c.shell && h.frozen && c.frozen) { ++pairs; gap = std::max(gap, Vector3Distance(h.goal, c.goal)); lag = std::max(lag, std::fabs(h.clock - c.clock)); lost += h.targetCarId < 0 && c.targetCarId < 0; }
        }
        for (int k : was6) if (std::find(now6.begin(), now6.end(), k) == now6.end()) ++fell;
        was6 = now6;
        if (!used && !now6.empty()) { used = true; host.DeployFlares(host.GetPlayerMutable(), true); }
    }
    Check(pairs > 200 && gap < 0.01f && lag < 0.06f && fell == 6 && lost > 20 && client.GetProjectiles().empty() && client.GetPlayer().secondaryAmmo == 0, "MORTIER EN LIGNE", "tire par le client : %d obus, ecart %.3f m et %.3f s, leurres de l'hote vus des deux cotes=%d", fell, gap, lag, lost > 20);
    both([&](DeathmatchWorld& w) { DmCar& c = w.GetCarsMutable()[2]; c.alive = true; c.hp = c.maxHp; c.respawnTimer = 0.0f; c.empTimer = 60.0f; });
    // Potato thrown by the client on the host, who hands it to the bot
    auto street = [&](float dz) { return Vector3{ o.x, ha.TerrainY(o.x, o.z + dz), o.z + dz }; };
    put(0, street(0.0f)); put(1, street(30.0f)); put(2, street(-150.0f));
    run(10);
    arm(1, DmWeaponKind::HotPotato);
    client.FireSecondary(client.GetPlayerMutable(), ca, true);
    run(6);
    const float th = host.GetCars()[0].potatoTimer, tc = client.GetCars()[0].potatoTimer;
    run(150);
    put(2, street(3.9f));
    run(6);
    const bool moved = host.GetCars()[2].potatoTimer > 0.0f && client.GetCars()[2].potatoTimer > 0.0f && host.GetCars()[0].potatoTimer <= 0.0f && client.GetCars()[0].potatoTimer <= 0.0f;
    const float was[4] = { host.GetCars()[0].potatoTimer, host.GetCars()[2].potatoTimer, client.GetCars()[0].potatoTimer, client.GetCars()[2].potatoTimer };
    put(0, street(60.0f));
    const float keep = host.GetCars()[2].potatoTimer; (void)keep;
    both([&](DeathmatchWorld& w) { w.GetCarsMutable()[2].potatoTimer = std::min(w.GetCarsMutable()[2].potatoTimer, 0.5f); }); // Before the bot drives back to somebody
    const int kills = host.GetCars()[1].kills;
    run(960);
    Check(th > 7.5f && std::fabs(th - tc) < 0.1f && moved && host.GetCars()[1].kills == kills + 1 && client.GetCars()[2].potatoTimer <= 0.0f, "PATATE EN LIGNE", "ville %u, collee a %.1f / %.1f s, refilee=%d (hote %.1f %.1f, client %.1f %.1f), kills du client=%d", openSeed, th, tc, moved, was[0], was[1], was[2], was[3], host.GetCars()[1].kills - kills);
    // Black hole opened by the host: the client pulls its own car
    put(0, street(0.0f)); put(1, street(52.0f)); put(2, street(-150.0f));
    run(10);
    arm(0, DmWeaponKind::BlackHole);
    host.GetPlayerMutable().aimbotHasTarget = false;
    host.FireSecondary(host.GetPlayerMutable(), ha, true);
    run(6);
    const bool open = host.GetVortices().size() == 1 && client.GetVortices().size() == 1 && Vector3Distance(host.GetVortices()[0].pos, client.GetVortices()[0].pos) < 0.1f;
    const Vector3 v = open ? host.GetVortices()[0].pos : o;
    const float far = std::hypot(client.GetPlayer().pos.x - v.x, client.GetPlayer().pos.z - v.z), hp = client.GetPlayer().hp;
    run(320);
    const float now = std::hypot(client.GetPlayer().pos.x - v.x, client.GetPlayer().pos.z - v.z);
    run(60);
    Check(open && client.GetVortices().empty() && (now < far || far < 6.0f) && client.GetPlayer().hp < hp, "TROU NOIR EN LIGNE", "ouvert au meme endroit, voiture du client de %.1f a %.1f m, touchee", far, now);
    // Ghost of the client, seen by the host, then its first shot
    put(0, street(0.0f)); put(1, street(52.0f));
    run(10);
    arm(1, DmWeaponKind::Ghost);
    client.FireSecondary(client.GetPlayerMutable(), ca, true);
    run(6);
    const bool gh = host.GetCars()[1].ghostTimer > 7.0f && client.GetPlayer().ghostTimer > 7.0f;
    arm(0, DmWeaponKind::Ghost);
    host.FireSecondary(host.GetPlayerMutable(), ha, true);
    run(120);
    const bool gc = client.GetCars()[0].ghostTimer > 0.0f;
    client.GetPlayerMutable().gatlingCooldown = 0.0f;
    client.FireGatling(client.GetPlayerMutable(), ca, true);
    run(6);
    Check(gh && gc && host.GetCars()[1].ghostTimer <= 0.0f && client.GetPlayer().ghostTimer <= 0.0f && host.GetCars()[0].ghostTimer > 0.0f, "FANTOME EN LIGNE", "cache des deux cotes, visible au premier tir");
}

} // namespace

bool RunDeathmatchTests(bool quick) {
    g_failed = 0;
    const char* only = std::getenv("DM_PART"); // Development: 1 = rules, 2 = network and display, 3 = whole matches, 4 = ruins and rare weapons, 5 = sight and carriers, 6 = mortar, several at the same time
    const int part = only ? std::atoi(only) : 0;
    if (part <= 1) {
    TestCity();
    TestVoice();
    TestSpawns();
    {
        Rig r;
        TestDriving(r);
        TestWalls();
        TestDestruction(r);
        TestWeapons(r);
        TestLock(r);
        TestRules(r);
        TestNewRules(r);
        TestCityLife(r);
        TestCollapseShape();
        TestFacades();
        TestAbilities();
        TestSwitch(r);
    }
    }
    if (part == 0 || part == 2) {
    TestUnderground();
    TestAutoScale();
    Check(TestUpdateRules(), "MISE A JOUR", "versions, archive et empreinte");
    TestHostClient();
    TestSwitchOnline();
    TestSmoothView();
    TestLanLoopback();
    }
    if (part == 0 || part == 4) {
    TestRuins();
    TestRareWeapons();
    TestRareOnline();
    }
    if (part == 0 || part == 6) TestMortar();
    if (part == 0 || part == 5) {
    TestSight();
    TestCarriers();
    }
    if (part == 0 || part == 3) TestAiMatches(quick);
    TraceLog(g_failed == 0 ? LOG_INFO : LOG_ERROR, "[DEATHMATCH-TEST] bilan: %d echec(s) [%s]", g_failed, g_failed == 0 ? "OK" : "FAIL");
    return g_failed == 0;
}

} // namespace game
