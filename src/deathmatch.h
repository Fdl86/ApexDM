#pragma once

#include "city_arena.h"
#include "config.h"
#include "input.h"
#include "net.h"
#include "fx_types.h"
#include "vehicles.h"
#include "raylib.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace game {

// What the player has just picked up, shown for a moment by the HUD
struct DmPickupToast {
    DmWeaponKind weapon = DmWeaponKind::None; // None = repair
    int          ammo   = 0;
    float        healed = 0.0f; // HP
    bool         wreck  = false;
    float        timer  = 0.0f;
};

// Pickup ids carried by the PickupTaken event (0..19 are the city pads)
constexpr int kPickupWreckOrb = 1000;
constexpr int kPickupOrbital  = 2000;

// weaponId codes of the city, carried by the CarExploded event
constexpr uint8_t kWeaponBall   = 250;
constexpr uint8_t kWeaponTanker = 249;

struct DmDamageRecord {
    int   attackerId = -1;
    float dmgAccum   = 0.0f;
    float lastHitAge = 0.0f;
};

struct DmCar {
    int         id               = 0;
    bool        isPlayer         = false;
    bool        isRemoteHuman    = false;
    std::string driverName;
    DmArchetype archetype        = DmArchetype::ArmoredMuscle;
    int         look             = 0;     // Style number: paint and equipment, see car_look.h

    // Spatial kinematics
    Vector3     pos{ 0, 0, 0 };
    Vector3     vel{ 0, 0, 0 };
    Vector3     impulse{ 0, 0, 0 };      // Decaying knockback velocity (blasts, rams)
    Vector3     surfaceUp{ 0, 1, 0 };
    float       yaw              = 0.0f;
    float       pitch            = 0.0f;
    float       roll             = 0.0f;
    float       forwardSpeed     = 0.0f;
    float       lateralSpeed     = 0.0f;
    float       verticalVel      = 0.0f;
    float       groundY          = 0.0f;
    bool        airborne         = false;
    bool        isUnderRoof      = false;
    float       steer            = 0.0f;
    float       steerAngle       = 0.0f;
    float       wheelSpin        = 0.0f;
    float       driftAmount      = 0.0f;
    float       turretYaw        = 0.0f;
    float       turretSpin       = 0.0f;

    // Combat health & visual/functional damage
    bool        alive            = true;
    float       hp               = 150.0f;
    float       maxHp            = 150.0f;
    float       wreckTimer       = 0.0f; // Time since death (5.0s charred hull / 3.0s respawn)
    float       respawnTimer     = 0.0f;
    float       invulnTimer      = 0.0f;
    float       visDmgFront      = 0.0f;
    float       visDmgRear       = 0.0f;
    float       visDmgLeft       = 0.0f;
    float       visDmgRight      = 0.0f;
    float       visDmgEngine     = 0.0f;
    bool        visFrontDet      = false;
    bool        visRearDet       = false;
    bool        visMirLDet       = false;
    bool        visMirRDet       = false;
    bool        visHlLBroken     = false;
    bool        visHlRBroken     = false;
    float       hitCooldown      = 0.0f;
    float       smokeAccum       = 0.0f;

    // Primary weapon (Gatling + semi-aimbot)
    float       gatlingHeat      = 0.0f;  // 0..100
    float       gatlingCooldown  = 0.0f;
    float       overheatTimer    = 0.0f;  // >0 locked out
    float       sinceShot        = 10.0f; // Time since the last bullet
    int         aimbotTargetId   = -1;    // Car ID or -1
    Vector3     aimbotTargetPos{ 0, 0, 0 };
    bool        aimbotHasTarget  = false;

    // Secondary weapon
    DmWeaponKind secondaryWeapon = DmWeaponKind::None;
    int          secondaryAmmo   = 0;
    float        secondaryCd     = 0.0f;
    int          superSalvoLeft  = 0;
    float        superSalvoTimer = 0.0f;
    float        wallTimer       = 0.0f;  // >0 while rubbing a wall
    float        pinTimer        = 0.0f;  // Time spent pinned around pinPos
    Vector3      pinPos{ 0, 0, 0 };
    int          missileLockId   = -1;
    float        missileLockProg = 0.0f;  // 0..1 (1.0 = locked)
    bool         missileWarning  = false; // True when an enemy homing missile is chasing this car
    float        warnTime        = 0.0f;  // How long the current missile warning has lasted
    float        lockTickTimer   = 0.0f;
    float        resetCooldown   = 0.0f;

    // Active combat states & countermeasures
    float       flaresCooldown   = 0.0f;
    float       missileEta       = 99.0f; // Seconds before the closest missile chasing this car hits
    float       empTimer         = 0.0f;  // >0 slowed & weapons blocked
    float       nitro            = kDM.nitroStart; // Gauge, 0..1
    bool        nitroOn          = false;
    float       nearMissCd       = 0.0f;
    float       nearMissFlash    = 0.0f;  // 1 -> 0: shown by the HUD
    int         skewered         = 0;     // Pedestrians on the spikes
    float       nitroRamTimer    = 0.0f;  // >0 +45% Vmax, 0 collision self-damage, plasma aura
    bool        mostWanted       = false;
    int         lastKillerId     = -1;

    // Launcher seen on the car
    DmWeaponKind mountWeapon     = DmWeaponKind::None;
    float       mountDeploy      = 0.0f;
    float       launchKick       = 0.0f;
    float       launcherYaw      = 0.0f;
    float       launcherRise     = 0.0f;
    float       empCharge        = 0.0f;  // Coil loading, then the wave

    // Ability of the car, triggered by the nitro
    float       abilityCd        = 0.0f;
    float       abilityTell      = 0.0f;  // Bots: charging, visible from outside
    float       flipTimer        = 0.0f;  // >0 lying on the roof: no control, no weapon
    float       ccImmune         = 0.0f;  // Neither flipped nor hooked again
    int         hookTarget       = -1;
    float       hookTimer        = 0.0f;
    float       hookLen          = 0.0f;
    float       hookArm          = 0.0f;  // Asked for: waits for a car within reach
    int         hookedBy         = -1;
    float       bulldozeTimer    = 0.0f;
    bool        aiBreach         = false; // Bot heading straight for a building

    // Score & match stats
    int         score            = 0;
    int         kills            = 0;
    int         deaths           = 0;
    int         assists          = 0;
    int         killStreak       = 0;
    int         bestStreak       = 0;
    float       lastKillTime     = -100.0f;
    int         multiKillCount   = 0;
    int         buildingsCollapsed = 0;
    int         ramKills         = 0;
    int         mineKills        = 0;
    int         trafficKills     = 0;
    int         rank             = 1;
    bool        eliminatedOT     = false; // Eliminated during Overtime sudden death

    // Damage history for Assists
    std::array<DmDamageRecord, 12> dmgHistory{};

    // AI combat state
    enum class AIState : uint8_t { Roam = 0, SeekRepair, SeekWeapon, SeekOrbitalDrop, Hunt, Evade };
    AIState     aiState          = AIState::Roam;
    int         aiTargetNode     = -1;
    int         aiTargetCarId    = -1;
    float       aiDecisionTimer  = 0.0f;
    float       aiStuckTimer     = 0.0f;
    float       aiReverseTimer   = 0.0f;
    float       aiReverseSteer   = 1.0f;
    int         aiStuckCount     = 0;
    float       aiBurstTimer     = 0.0f;  // Time left to shoot (> 0) or to hold fire (< 0)
    float       aiSteer          = 0.0f;  // Hands on the wheel: never jumps
    float       aiLane           = 0.0f;  // Place on the road, changes slowly
    float       aiLaneGoal       = 0.0f;
    float       aiLaneTimer      = 0.0f;
    float       aiFlankSide      = 1.0f;  // Side by which the target is passed
    float       aiFlankTimer     = 0.0f;
    float       aiPace           = 1.0f;  // Mood of the moment: flat out or careful
    float       aiFlareDelay     = -1.0f; // Reaction to the missile on its way
    int     aiWall          = -1;    // Building the bot is shooting down while nobody is in sight
    float   aiWallTimer     = 0.0f;
    int         aiAimId          = -1;    // Car in the sights, and for how long: reaction, then the aim tightens
    float       aiAimTime        = 0.0f;
    float       aiAimLost        = 0.0f;
    bool        aiMayShoot       = false; // Only a few bots at a time are allowed to shoot at a human
    Vector3     aiGoal{ 0, 0, 0 };
    bool        aiDirect         = false; // Goal in plain sight: no need for the road graph
    std::vector<int> aiPath;
    size_t      aiPathIdx        = 0;
    float       aiRepathTimer    = 0.0f;

    // Network interpolation target
    bool        netHasTarget     = false;
    Vector3     netTargetPos{ 0, 0, 0 };
    Vector3     netTargetVel{ 0, 0, 0 };
    float       netTargetYaw     = 0.0f;
    uint16_t    netLastSeq       = 0;
    float       netIgnoreTimer   = 0.0f;  // Just respawned: drop packets still describing the wreck
    float       netFireBudget    = 4.0f;  // Remote gatling rate limiter
    float       netHitDmg        = 0.0f;  // Host: damage waiting for the next HitConfirm
    int         netHitBy         = -1;
    uint8_t     netHitWeapon     = 0;
    Vector3     netHitImpulse{ 0, 0, 0 };

    Vector3 GetForward() const { return { std::sin(yaw), 0.0f, std::cos(yaw) }; }
    Vector3 GetRight()   const { return { -std::cos(yaw), 0.0f, std::sin(yaw) }; } // Driver's right-hand side
    float   FlipAngle() const; // Turned over by the blade, 0..2 PI
    Matrix  BuildWorldMatrix() const;
    VehicleVisualDamage BuildVisualDamage(float animTime) const;
    bool    HasSpikes() const { return (look & kLookSpikes) != 0; }
    float   GetPointsMult() const { return 1.0f + kDM.skewerMultStep * static_cast<float>(skewered); }
    float   GetHpFrac() const { return (maxHp > 1.0f) ? std::clamp(hp / maxHp, 0.0f, 1.0f) : 0.0f; }
};

struct DmProjectile {
    int          id           = 0;
    DmWeaponKind kind         = DmWeaponKind::Rockets;
    int          ownerId      = -1;
    Vector3      pos{ 0, 0, 0 };
    Vector3      vel{ 0, 0, 0 };
    float        life         = 4.0f;
    int          targetCarId  = -1; // Homing missile target
    int          decoyFlareId = -1; // Redirected flare target
    bool         active       = true;
    // Drawing only: leaves the tube, then joins the simulated path (a missile climbs before it dives)
    Vector3      tubeOff{ 0, 0, 0 };
    float        age          = 0.0f;
    float        trail        = 0.0f;
    Vector3 DrawPos(float later = 0.0f) const;
    Vector3 DrawDir() const;
};

struct DmMine {
    int     id          = 0;
    int     ownerId     = -1;
    Vector3 pos{ 0, 0, 0 };
    float   armTimer    = 0.8f;
    float   life        = 35.0f;
    bool    active      = true;
    Vector3 from{ 0, 0, 0 };      // Mouth of the dispenser
    float   age         = 1.0f;
    Vector3 DrawPos() const;
};

struct DmFlare {
    int     id       = 0;
    int     ownerId  = -1;
    Vector3 pos{ 0, 0, 0 };
    Vector3 vel{ 0, 0, 0 };
    float   life     = 1.2f;
    bool    active   = true;
};

struct DmTracer {
    Vector3 start{ 0, 0, 0 };
    Vector3 end{ 0, 0, 0 };
    Color   color{ 255, 226, 98, 255 };
    float   life = 0.11f;
    float   maxLife = 0.11f;
    int     shooterId = -1;
};

struct DmShockwave {
    Vector3 pos{ 0, 0, 0 };
    float   radius    = 1.0f;
    float   maxRadius = 12.0f;
    Color   color{ 255, 164, 48, 255 };
    float   life      = 0.45f;
    float   maxLife   = 0.45f;
    bool    electric  = false; // EMP dome instead of a blast
};

struct DmDebrisBlock {
    Vector3 pos{ 0, 0, 0 };
    Vector3 vel{ 0, 0, 0 };
    Vector3 rot{ 0, 0, 0 };
    Vector3 angVel{ 0, 0, 0 };
    float   size  = 1.0f;
    Color   color{ 90, 96, 112, 255 };
    float   life  = 3.0f;
    float   groundY = 0.0f;
};

struct DmWreckOrb {
    Vector3 pos{ 0, 0, 0 };
    float   life   = 12.0f;
    bool    active = true;
};

struct DmTrafficUnit {
    int     id          = 0;
    bool    isDrone     = false;
    bool    isVan       = false;
    bool    isTanker    = false; // Mad tanker: crosses the city from time to time
    float   life        = 0.0f;  // Tanker: seconds left before it drives away
    bool    alive       = true;
    float   hp          = 35.0f;
    float   maxHp       = 35.0f;
    float   speed       = 20.0f;
    float   respawnTimer = 0.0f;
    Vector3 pos{ 0, 0, 0 };
    float   yaw         = 0.0f;
    int     curNode     = 0;
    int     nextNode    = 1;
    bool    netHasTarget = false;
    Vector3 netTargetPos{ 0, 0, 0 };
    Color   color{ 82, 210, 255, 255 };
};

enum class PedState : uint8_t { Walk = 0, Panic, Impaled, Flying, Hidden };

struct DmPedestrian {
    PedState state = PedState::Hidden;
    Vector3  pos{ 0, 0, 0 };
    Vector3  vel{ 0, 0, 0 };
    float    yaw    = 0.0f, pitch = 0.0f, spin = 0.0f; // pitch and spin: tumbling in the air
    float    timer  = 0.0f;  // Panic, rest on the ground or absence
    float    speed  = 1.5f;
    // Walk around a block: distance along its pavement
    int      bx = 4, bz = 4, way = 1;
    float    s = 0.0f, lane = 0.0f;
    Vector3  off{ 0, 0, 0 }; // Way back to the pavement after a fright
    Vector3  dir{ 0, 0, 1 }; // Flight
    int      carId = -1, slot = 0;
    bool     resting = false;
    float    predict = 0.0f; // Client: hit seen here first, the host is not listened to for a moment
    Vector3  netPos{ 0, 0, 0 };
};

// Wrecking ball of a crane
struct DmWreckingBall {
    enum class State : uint8_t { Hanging = 0, Falling, Rolling, Gone };
    State    state   = State::Hanging;
    float    hp      = 30.0f;
    Vector3  pos{ 0, 0, 0 };
    Vector3  vel{ 0, 0, 0 };
    float    way     = 1.0f; // Direction along the avenue
    float    speed   = 0.0f;
    float    roll    = 0.0f;
    float    timer   = 0.0f;
    int      ownerId = -1;
    uint32_t hitMask = 0u;
    int      lastBuilding = -1;
};

struct DmKillfeedEntry {
    std::string killer;
    std::string victim;
    std::string weapon;
    bool        isBounty = false;
    bool        isEnv    = false;
    float       timer    = 6.0f;
};

struct DmAwardResult {
    const char* title      = "";
    std::string winnerName;
    int         winnerId   = -1;
    int         statValue  = 0;
    bool        playerWon  = false;
};

struct DmAudioEvents {
    bool  gatlingShot     = false;
    bool  gatlingMine     = false;  // Shot by the local player
    float gatlingGain     = 0.0f;   // Closest other cannon, 0..1
    float gatlingFar      = 0.0f;   // Its distance, 0..1
    bool  pedHit          = false;
    bool  pedScream       = false;
    bool  nitroStart      = false;
    bool  nearMiss        = false;
    bool  ballDrop        = false;
    bool  ballHit         = false;
    bool  hookFire        = false;
    bool  abilityCharge   = false;
    bool  tankerHorn      = false;
    bool bulletHit        = false; // The player's own bodywork is hit by a bullet
    bool rocketFire       = false;
    bool lockOnTick       = false;
    bool missileFire      = false;
    bool flaresDeploy     = false;
    bool mineDrop         = false;
    bool explosion        = false;
    bool chainExplosion   = false;
    bool buildingCollapse = false;
    bool buildingTremble  = false;
    bool empPulse         = false;
    bool nitroRamStart    = false;
    bool blackoutStart    = false;
    bool orbitalDrop      = false;
    bool pickup           = false;
    bool killConfirm      = false;
    bool playerDied       = false;
    void Clear() { *this = DmAudioEvents{}; }
};

// Tells the player where the bullets and blasts that hurt them come from
struct DmHitIndicator {
    int     attackerId = -1;
    Vector3 from{ 0, 0, 0 };
    float   life       = 0.0f;  // 1 -> 0
    float   power      = 0.0f;  // 0..1: thickness of the arc
};

struct DmPostFxState {
    float hitFlash        = 0.0f; // 0..1 red screen edges when the player is hit
    float chromaSpike     = 0.0f; // 0..1 (+2.5 px)
    float bloomFlash      = 0.0f; // 0..1
    float hitstopTimer    = 0.0f; // Local-only micro slow-mo
    float shakeIntensity  = 0.0f;
    Vector3 shakeDir{ 0, 0, 0 };
    float lowHpPulse      = 0.0f;
    float outOfZoneArc    = 0.0f;
};

// Light and weather of the moment. The four weights add up to 1, so that every mood melts into the next one
struct DmSky {
    float day = 0.0f, dusk = 0.0f, night = 1.0f, black = 0.0f;
    float rain = 0.0f, wet = 0.0f;
    float time = 0.0f;
    float Mix(float d, float k, float n, float b) const { return d * day + k * dusk + n * night + b * black; }
    Vector3 Mix3(Vector3 d, Vector3 k, Vector3 n, Vector3 b) const { return { Mix(d.x, k.x, n.x, b.x), Mix(d.y, k.y, n.y, b.y), Mix(d.z, k.z, n.z, b.z) }; }
    // Electricity of one building or lamp, 0..1: during a blackout they go out, and come back, one after the other
    float Power(uint32_t seed) const;
};

class DeathmatchWorld {
public:
    void SetupMatch(CityArena& arena, const Settings& settings, bool attractMode = false);
    void SetupMultiplayerMatch(CityArena& arena, const Settings& settings,
                               int localSlot, const std::vector<NetLobbyPlayer>& lobbyPlayers,
                               bool isHost);

    void Step(float dt, CityArena& arena, const ControlInput& playerInput, const Settings& settings);

    // The simulation runs at 120 Hz, the screen at any rate: pictures show a pose between the last two steps.
    // BeginSmoothView moves everything there (alpha: 0 = previous step, 1 = last step), EndSmoothView puts it back
    void BeginSmoothView(float alpha);
    void EndSmoothView();

    // Explicit test/gameplay action triggers (also reused by --smoke-test!)
    void FireGatling(DmCar& shooter, CityArena& arena, bool broadcast = true);
    void FireSecondary(DmCar& shooter, CityArena& arena, bool broadcast = true);
    void DeployFlares(DmCar& shooter, bool broadcast = true);
    void TriggerEmpWave(DmCar& shooter, CityArena& arena);
    void ApplyDamageToCar(DmCar& victim, float dmg, int attackerId, DmWeaponKind weapon,
                          CityArena& arena, Vector3 hitDir, bool isEnvCollapse = false,
                          bool isChainProp = false, bool isRam = false);

    // Weapon in hand + its pickup message (screenshots)
    void GiveWeaponForTest(DmWeaponKind w, int ammo) {
        DmCar& c = GetPlayerMutable();
        c.secondaryWeapon = w; c.secondaryAmmo = ammo;
        if (pickupToast_.timer <= 0.0f) pickupToast_ = { w, ammo, 45.0f, false, kDM.pickupToastSec };
    }
    // What the local player sees: anything on the screen can be locked by the homing missiles
    // Car that the harpoon would catch right now, -1 = none
    int  FindHookTarget(const DmCar& car, const CityArena& arena) const;
    void SetPlayerView(Vector3 eye, Vector3 target, float fovyDeg, float aspect);
    // Drives a single car for one step (used by the automated tests)
    void UpdateCarForTest(int idx, const ControlInput& in, CityArena& arena, float dt) {
        UpdateCarPhysics(cars_[static_cast<size_t>(idx)], in, arena, dt);
    }
    void HitBuildingForTest(CityArena& arena, int idx, float& seconds, int& stages);
    void StageForTest(int demo, const CityArena& arena); // Screenshots of the abilities
    void UpdatePairsForTest(CityArena& arena, float dt) { UpdateHooks(arena, dt); UpdateCarCollisions(arena); }

    void PlaceCarForTest(int idx, Vector3 pos, float yaw) { ResetCarAt(cars_[static_cast<size_t>(idx)], pos, yaw); }

    void DropCraneForTest(int craneId, int carId, CityArena& arena) { DropCrane(craneId, carId, 1.0f, arena); }
    void SpawnTankerForTest(CityArena& arena) { for (auto& u : traffic_) if (u.isTanker) { u.respawnTimer = 0.0f; } UpdateTrafficAndDrones(arena, 0.001f); }
    void SplashForTest(Vector3 at, float radius, float carDmg, float bldgDmg, int owner, CityArena& arena) { ApplySplashDamage(at, radius, carDmg, bldgDmg, owner, DmWeaponKind::Rockets, arena, false); }
    void ImpaleForTest(int i, int carId) { DmPedestrian& p = peds_[static_cast<size_t>(i)]; p.state = PedState::Impaled; p.carId = carId; }
    void PlacePedForTest(int i, Vector3 pos) { DmPedestrian& p = peds_[static_cast<size_t>(i)]; p.state = PedState::Panic; p.timer = 5.0f; p.pos = pos; p.dir = { 0, 0, 0 }; }

    // Combat AI computation
    ControlInput ComputeCombatAI(DmCar& car, CityArena& arena, float dt);

    // Networking (Host-Authoritative)
    NetCarPacket BuildCarPacket(int carIdx) const;
    void ApplyRemoteCarPacket(const NetCarPacket& pkt);
    void ApplyRemoteDmFire(const NetDmFirePacket& pkt, CityArena& arena);
    void ApplyHostDmEvent(const NetDmEventPacket& ev, CityArena& arena);
    NetDmScoreSyncPacket BuildDmScoreSync() const;
    void ApplyHostDmScoreSync(const NetDmScoreSyncPacket& sync);
    NetDmPedPacket BuildPedPacket();                    // Next slice of the crowd
    void ApplyPedPacket(const NetDmPedPacket& pkt);
    NetDmTrafficPacket BuildTrafficPacket() const;
    void ApplyTrafficPacket(const NetDmTrafficPacket& pkt);
    void ConvertToBot(int carId); // Host: a disconnected human is taken over by the AI
    void ConsumeOutgoingDmFires(std::vector<NetDmFirePacket>& outFires);
    void ConsumeOutgoingDmEvents(std::vector<NetDmEventPacket>& outEvents);

    // Queries
    const std::vector<DmCar>&           GetCars() const           { return cars_; }
    std::vector<DmCar>&                 GetCarsMutable()          { return cars_; }
    const DmCar&                        GetPlayer() const;
    DmCar&                              GetPlayerMutable();
    int                                 GetLocalPlayerIndex() const { return localPlayerIdx_; }
    const std::vector<DmProjectile>&    GetProjectiles() const    { return projectiles_; }
    const std::vector<DmMine>&          GetMines() const          { return mines_; }
    const std::vector<DmFlare>&         GetFlares() const         { return flares_; }
    const std::vector<DmTracer>&        GetTracers() const        { return tracers_; }
    const std::vector<DmShockwave>&     GetShockwaves() const     { return shockwaves_; }
    const std::vector<DmDebrisBlock>&   GetDebris() const         { return debris_; }
    const std::vector<DmWreckOrb>&      GetWreckOrbs() const      { return wreckOrbs_; }
    const std::vector<DmTrafficUnit>&   GetTraffic() const        { return traffic_; }
    const std::vector<DmPedestrian>&    GetPeds() const           { return peds_; }
    const std::vector<DmWreckingBall>&  GetBalls() const          { return balls_; }
    bool    IsTankerActive() const { return !traffic_.empty() && traffic_.back().isTanker && traffic_.back().alive; }
    Vector3 GetTankerPos() const   { return traffic_.empty() ? Vector3{ 0, 0, 0 } : traffic_.back().pos; }
    const std::vector<DmKillfeedEntry>& GetKillfeed() const       { return killfeed_; }
    const std::vector<DmAwardResult>&   GetAwards() const         { return awards_; }
    const std::vector<DetachedCarPart>& GetDetachedParts() const  { return detachedParts_; }
    const std::vector<Particle>&        GetParticles() const      { return particles_; }
    const DmPickupToast&                GetPickupToast() const    { return pickupToast_; }
    const std::vector<ScorchMark>&      GetScorches() const       { return scorches_; }

    DmAudioEvents&       AudioEvents()       { return audioEvents_; }
    const DmPostFxState& GetPostFx() const   { return postFx_; }
    const std::vector<DmHitIndicator>& GetHitIndicators() const { return hitIndicators_; }
    float GetMatchTime() const               { return matchTime_; }
    float GetTimeRemaining() const           { return timeRemaining_; }
    bool  IsMatchOver() const                { return matchOver_; }
    bool  IsOvertime() const                 { return overtimeActive_; }
    float GetOvertimeRadius() const          { return overtimeRadius_; }
    bool  IsBlackoutActive() const           { return blackoutTimer_ > 0.0f; }
    float GetBlackoutRemaining() const       { return blackoutTimer_; }
    bool  IsOrbitalDropActive() const        { return orbitalActive_; }
    Vector3 GetOrbitalDropPos() const        { return orbitalPos_; }
    int   GetMostWantedId() const            { return mostWantedId_; }
    bool  IsMultiplayer() const              { return isMultiplayer_; }
    bool  IsHost() const                     { return isHost_; }
    bool  IsAuthority() const                { return !isMultiplayer_ || isHost_; }
    bool  IsHitMarkerActive() const          { return hitMarkerTimer_ > 0.0f; }
    bool  IsWeakPointHit() const             { return weakHitTimer_ > 0.0f; }
    DmWinFormat GetFormat() const            { return format_; }
    int   GetKillLimit() const               { return killLimit_; }
    bool  IsHighIntensityMusic() const;
    int   GetKillcamKillerId() const         { return killcamKillerId_; }
    const std::string& GetKillcamWeapon() const { return killcamWeapon_; }
    float GetKillcamTimer() const            { return killcamTimer_; }
    const std::string& GetAnnouncerText() const { return announcerText_; }
    const std::string& GetAnnouncerSub() const  { return announcerSub_; }
    Color GetAnnouncerColor() const          { return announcerColor_; }
    float GetAnnouncerTimer() const          { return announcerTimer_; }
    DmAmbiance GetAmbiance() const           { return ambiance_; }
    DmSky GetSky() const;
    void  SetSkyForTest(float clock, float blackoutLeft) { skyClock_ = clock; blackoutTimer_ = blackoutLeft; }
    float GetEndTime() const                 { return endTime_; } // Seconds since the end of the match

    // Helper for semi-aimbot cone test
    int FindSemiAimbotTarget(const DmCar& shooter, const CityArena& arena,
                             float range, float coneCos, Vector3& outTargetPos) const;

private:
    struct ViewPose { Vector3 pos{}, up{ 0, 1, 0 }; float yaw = 0, pitch = 0, roll = 0, groundY = 0, wheelSpin = 0, steer = 0, turretYaw = 0; bool alive = true; };
    static ViewPose PoseOf(const DmCar& c);
    std::vector<ViewPose> prevCars_, trueCars_;       // Poses before the last step, real poses during a smooth view
    std::vector<ViewPose> prevTraffic_, trueTraffic_;
    std::vector<Vector3>  trueFx_;                    // Real positions of projectiles, flares, debris, particles, torn parts
    float                 lastSimDt_ = 0.0f, trueTime_ = 0.0f;
    bool                  smoothView_ = false;

    std::vector<DmCar>           cars_;
    std::vector<DmProjectile>    projectiles_;
    std::vector<DmMine>          mines_;
    std::vector<DmFlare>         flares_;
    std::vector<DmTracer>        tracers_;
    std::vector<DmShockwave>     shockwaves_;
    std::vector<DmDebrisBlock>   debris_;
    struct PlayerView { bool valid = false; Vector3 eye{}, fwd{ 0, 0, 1 }; float tanH = 1.0f, tanV = 1.0f; };
    PlayerView                   playerView_;
    std::vector<DmWreckOrb>      wreckOrbs_;
    std::vector<DmTrafficUnit>   traffic_;
    std::vector<DmPedestrian>    peds_;
    std::vector<DmWreckingBall>  balls_;
    std::vector<Vector3>         prevCarVel_;     // Shocks that throw the pedestrians off
    size_t                       pedCursor_ = 0;  // Next slice sent to the clients
    uint32_t                     tick_ = 0;
    Vector3                      viewEye_{ 0, 0, 0 }; // Camera: effects are made around it
    bool                         blood_ = false;
    bool                         fxHigh_ = true;   // Pieces and shards: fewer below the high graphics level
    uint8_t                      envCode_ = 0;    // Ball or tanker being applied: name of the weapon in the kill feed
    std::vector<DmKillfeedEntry> killfeed_;
    std::vector<DmAwardResult>   awards_;
    std::vector<DetachedCarPart> detachedParts_;
    std::vector<Particle>        particles_;
    std::vector<ScorchMark>      scorches_;
    DmPickupToast                pickupToast_{};

    std::vector<NetDmFirePacket>  outgoingFires_;
    std::vector<NetDmEventPacket> outgoingEvents_;

    DmAudioEvents audioEvents_{};
    DmPostFxState postFx_{};
    std::vector<DmHitIndicator> hitIndicators_;
    float         bulletHitSfxCd_   = 0.0f;

    int           localPlayerIdx_   = 0;
    bool          isMultiplayer_    = false;
    bool          isHost_           = true;
    bool          attractMode_      = false;
    DmWinFormat   format_           = DmWinFormat::TimeAndKills;
    int           killLimit_        = 15;
    DmAmbiance    ambiance_         = DmAmbiance::NeonRain;
    bool          functionalDmg_    = true;
    int           difficulty_       = 1;

    float         matchTime_        = 0.0f;
    float         timeRemaining_    = 300.0f;
    bool          matchOver_        = false;
    bool          overtimeActive_   = false;
    float         overtimeTimer_    = 0.0f;
    float         overtimeRadius_   = 550.0f;
    const CityArena* city_          = nullptr; // Ground of the current match, for the effects
    int           mostWantedId_     = -1;

    float         eventTimer_       = 90.0f;
    bool          nextEventOrbital_ = false;
    float         blackoutTimer_    = 0.0f;
    float         skyClock_         = 0.0f; // Dynamic mode
    float         endTime_          = 0.0f;
    bool          orbitalActive_    = false;
    Vector3       orbitalPos_{ 0, 0, 0 };

    uint32_t      tiedMask_         = 0u;   // Overtime: cars tied for the first place
    int           otWinnerId_       = -1;
    float         hitMarkerTimer_   = 0.0f;
    float         weakHitTimer_     = 0.0f;
    float         hitFlushTimer_    = 0.0f;
    const NetDmFirePacket* remoteShot_ = nullptr; // Set while replaying a shot received from the network

    float         killcamTimer_     = 0.0f;
    int           killcamKillerId_  = -1;
    std::string   killcamWeapon_;

    std::string   announcerText_;
    std::string   announcerSub_;
    Color         announcerColor_{ 255, 214, 52, 255 };
    float         announcerTimer_   = 0.0f;

    uint32_t      rngState_         = 0x2077C0DEu;
    int           nextProjId_       = 1;
    int           nextMineId_       = 1;
    int           nextFlareId_      = 1;

    // Life of the city (city_life.cpp)
    void SpawnPedestrians(const CityArena& arena);
    bool PlacePedestrian(DmPedestrian& p, const CityArena& arena, float minCarDist);
    void BackToPavement(DmPedestrian& p, const CityArena& arena);
    void FrightenPeds(Vector3 from, float radius);
    void ThrowPed(DmPedestrian& p, Vector3 vel);
    void HitPeds(CityArena& arena);
    void UpdatePedestrians(CityArena& arena, float dt);
    void ReleasePeds(int carId, int keep, Vector3 vel);
    void UpdateNitro(DmCar& car, bool wanted, float dt);
    // Launchers (launchers.cpp)
    void UpdateLauncher(DmCar& car, CityArena& arena, float dt);
    Vector3 LauncherMouth(const DmCar& car, DmWeaponKind weapon, int round) const; // World position
    void LaunchFx(DmCar& car, DmProjectile& pr, int round);
    void TrailFx(DmProjectile& pr, Vector3 nextPos, float dt);
    void ProjectileBlastFx(const DmProjectile& pr, float radius);
    // Abilities (abilities.cpp)
    bool AbilityReady(const DmCar& car) const;
    bool CanBlade(const DmCar& att, const DmCar& vic) const;
    void FlipCar(DmCar& vic, DmCar& att, CityArena& arena);
    void ShootHook(DmCar& car, const CityArena& arena);
    void AttachHook(DmCar& car, DmCar& vic);
    void ReleaseHook(DmCar& car);
    void UpdateHooks(CityArena& arena, float dt);
    void Bulldoze(DmCar& car, CityArena& arena);
    void BreachBuilding(DmCar& car, int buildingIdx, CityArena& arena);
    bool BotWantsAbility(DmCar& car, const CityArena& arena, float dist, float diff) const;
    void StartAbilityCooldown(DmCar& car) const;
    void UpdateNearMiss(DmCar& car, const CityArena& arena, float dt);
    bool BallTargetFor(const DmCar& shooter, const CityArena& arena, Vector3& outPos) const;
    int  BallOnRay(Vector3 origin, Vector3 dir, float maxDist, const CityArena& arena, float& outDist) const;
    void DamageBall(int craneId, float dmg, int carId, CityArena& arena);
    void DropCrane(int craneId, int carId, float way, CityArena& arena);
    void UpdateCranes(CityArena& arena, float dt);
    void UpdateTanker(DmTrafficUnit& u, CityArena& arena, float dt);
    void ExplodeTanker(DmTrafficUnit& u, int byCarId, CityArena& arena);
    void DamageTraffic(DmTrafficUnit& u, float dmg, int byCarId, CityArena& arena);
    void UpdateCollapse(CityArena& arena, int idx, float dt);

    void SpawnTrafficAndDrones(const CityArena& arena);
    void PlaceTrafficUnit(DmTrafficUnit& u, const CityArena& arena, float minPlayerDist);
    float FloorUnder(Vector3 pos) const;
    // Facades (facades.cpp)
    void DamageBuilding(CityArena& arena, int idx, float dmg, int attackerId);
    void GatlingOnFacade(CityArena& arena, int idx, Vector3 at, int attackerId);
    void HitFacade(CityArena& arena, int idx, Vector3 at, float r, int chunks);
    void PickBotWall(DmCar& car, const CityArena& arena, float dt);
    void DropChunk(Vector3 pos, Vector3 vel, float size, float floorY, const CityBuilding& b);
    void UpdateFacade(CityArena& arena, int idx, float dt);
    int  PickTrafficNode(const CityArena& arena, int from, int cameFrom);
    void DestroyTrafficUnit(DmTrafficUnit& u, int byCarId);
    void ResetCarAt(DmCar& car, Vector3 pos, float yaw);
    void RespawnCarAt(DmCar& car, Vector3 pos, float yaw);
    void RepairBodywork(DmCar& car);
    void EmitSparks(Vector3 pos, int count, Color col);
    void ApplyVisualHit(DmCar& victim, float visInc, Vector3 hitDir);
    void ApplyImpulse(DmCar& car, Vector3 impulse);
    void PresentPlayerHit(int attackerId, float dmg, bool bullet);
    void PresentCarExplosion(const NetDmEventPacket& ev);
    void TickCombatTimers(DmCar& car, CityArena& arena, bool firing, float dt);
    bool IsLockable(const DmCar& shooter, const CityArena& arena, int targetId) const;
    void CollideWithProps(DmCar& car, CityArena& arena, float dt);
    void DetonateMine(DmMine& m, CityArena& arena, int directCarId);
    void GivePickup(DmCar& car, int pickupId, DmWeaponKind weapon, float heal, Vector3 at);
    void PresentPickup(DmCar& car, int pickupId, float healed);
    void StartCityEvent(bool orbital, Vector3 at);
    void StartOvertime(CityArena& arena);
    void ResolveOvertimeKill(int killerId, int victimId);
    bool IsBot(const DmCar& c) const { return !c.isRemoteHuman && (!c.isPlayer || attractMode_); }
    const DmBotSkill& Skill() const  { return kDM.bots[std::clamp(difficulty_, 0, 2)]; }
    void UpdateBotAim(DmCar& car, float dt);
    void ChooseAIGoal(DmCar& car, const CityArena& arena);
    Vector3 FollowAIPath(DmCar& car, const CityArena& arena, float dt, float& outMaxSpeed);
    void UpdateRemoteCar(DmCar& c, CityArena& arena, float dt);
    void FlushHitConfirms(float dt);
    void StepAfterEnd(float dt, CityArena& arena, const ControlInput& playerInput);
    void UpdateEffects(float dt);
    void PlaceCarAtBestRespawn(DmCar& car, const CityArena& arena);
    void PushAnnouncer(const std::string& text, const std::string& sub, Color col, float dur = 2.4f);
    void AddExplosionFx(Vector3 pos, float radius, Color col, int debrisCount = 10);
    void AddEmpFx(Vector3 pos, float radius, Color col);
    Particle* AddParticle(ParticleKind kind, Vector3 pos, Vector3 vel, Color col, float size, float life, float grow); // nullptr when full
    void AddShakeFrom(Vector3 pos, float power);
    void DetachCarVisualPart(DmCar& car, DetachedPartKind kind, Vector3 hitDir);
    void ExplodeProp(CityArena& arena, int propIdx);
    void ExplodeCar(DmCar& victim, int killerId, DmWeaponKind weapon, CityArena& arena,
                    bool isEnvCollapse, bool isChainProp, bool isRam);
    void ApplySplashDamage(Vector3 center, float radius, float carDmg, float bldgDmg,
                           int ownerId, DmWeaponKind weapon, CityArena& arena,
                           bool isChainProp = false, int ignoreCarId = -1, int ignoreBuildingIdx = -1);
    void UpdateCarPhysics(DmCar& car, const ControlInput& in, CityArena& arena, float dt);
    void UpdateCarCollisions(CityArena& arena);
    void UpdateProjectilesAndMines(CityArena& arena, float dt);
    void UpdateBuildingsAndProps(CityArena& arena, float dt);
    void UpdateTrafficAndDrones(CityArena& arena, float dt);
    void UpdatePadsAndOrbs(CityArena& arena, float dt);
    void UpdateCityEventsAndOvertime(CityArena& arena, float dt);
    void UpdateStandingsAndMostWanted();
    void FinishMatch();
    void ComputeAwards();
    DmWeaponKind RollWeightedWeapon();
};

} // namespace game
