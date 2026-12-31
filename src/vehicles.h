#pragma once

#include "config.h"
#include "raylib.h"
#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace game {

constexpr float kGatlingAxisY   = 0.30f; // Barrel axis above the turret pivot
constexpr float kGatlingMuzzleZ = 1.30f;

struct WheelSpec {
    Vector3 offset;     // Local offset from vehicle origin (nose = +Z, up = +Y, left = +X)
    float   radius;
    float   width;
    bool    isFront;
};

struct VehicleLightAnchor {
    Vector3 localPos;
};

enum class VehicleMaterialLayer : int {
    Paint  = 0, // Bodywork: carries the procedural pattern
    Accent = 1, // Parts painted with the second colour, no pattern
    Detail = 2, // Carbon, steel, chrome and lamps
    Wheel  = 3, // Rubber and rims
    Glass  = 4  // Tinted glass, drawn last
};
using VehicleLayerHook = void(*)(VehicleMaterialLayer layer, void* userData);

enum class DetachedPartKind : uint8_t {
    Front   = 0,
    Rear    = 1,
    MirrorL = 2,
    MirrorR = 3
};

// Purely visual progressive damage state passed to VehicleAssets::DrawVehicle / DrawInkOutline (0 physics impact)
struct VehicleVisualDamage {
    float    front           = 0.0f; // 0..1 front wing / splitter / hood pod
    float    rear            = 0.0f; // 0..1 rear wing / fascia
    float    left            = 0.0f; // 0..1 left flank (+X) / left mirror / left optics
    float    right           = 0.0f; // 0..1 right flank (-X) / right mirror / right optics
    float    engine          = 0.0f; // 0..1 engine bay soot & smoke
    bool     frontDetached   = false;
    bool     rearDetached    = false;
    bool     mirrorLDetached = false;
    bool     mirrorRDetached = false;
    float    speedFrac       = 0.0f; // 0..1 for high-speed aerodynamic flutter
    float    animTime        = 0.0f; // world time for flutter oscillation
    uint32_t seed            = 0;    // deterministic per-car bend variation
};

struct VehiclePartModel {
    Model   primary{};
    Model   detail{};
    Vector3 pivot{ 0.0f, 0.0f, 0.0f };
    bool    valid = false;
};

struct VehicleModelSet {
    Model primaryBody{};      // Bodywork, tinted with CarLook::primary
    Model accentBody{};       // Sills, scoops, splitter: CarLook::secondary
    Model cabinPrimaryBody{}; // Roof and pillars (hidden in the cockpit view)
    Model cabinDetailBody{};  // Interior, driver, window guards, roof gear (hidden in the cockpit view)
    Model detailBody{};       // Vertex-coloured trim: lamps, grille, vents, exhausts, plates
    Model glassBody{};
    Model frontWheel{};       // Outer face at +X
    Model rearWheel{};
    Model frontHub{};         // Brake disc and caliper: steers, never spins
    Model rearHub{};
    VehiclePartModel frontPart{};   // Ram: also used as tumbling debris once torn off
    VehiclePartModel rearPart{};
    VehiclePartModel mirrorLeft{};
    VehiclePartModel mirrorRight{};
    std::array<WheelSpec, 4> wheels{};
    Vector3 cockpitEyeOffset{};
    Vector3 mirrorEyeOffset{};
    std::array<VehicleLightAnchor, 2> headlights{};
    std::array<VehicleLightAnchor, 2> taillights{};
    Vector3 turretPivot{ 0.0f, 1.38f, 0.1f };
    Vector3 mountSide{ 0.6f, 1.5f, 0.0f };   // Launchers, mirrored on both sides of the roof
    Vector3 mountRear{ 0.0f, 1.0f, -1.9f };  // Mines, nitro and coil on the boot
    Vector3 mountFlank{ 1.0f, 1.0f, -0.2f }; // Rocket tubes, on both shoulders
    Vector3 mountFlare{ 0.7f, 1.0f, -2.0f }; // Flare ejectors, on both sides of the tail
    Vector3 mountTop{ 0.0f, 1.4f, -0.6f };   // Missile launcher, behind the cannon
    Vector3 mountNose{ 0.0f, 0.5f, 2.2f };   // Blade of the nitro ram
    Vector3 mountHood{ 0.0f, 1.0f, 1.8f };   // Accessories of the Garage: end of the bonnet, grille (in front of the ram), back of the car
    Vector3 mountGrille{ 0.0f, 0.6f, 2.6f };
    Vector3 mountTail{ 0.0f, 0.7f, -2.5f };
    Vector3 exhaustPos{ 0.5f, 0.4f, -2.4f };
    Vector4 doorLines{ 0.4f, -0.8f, 0.4f, 1.0f }; // Door front z, door rear z, sill y, bonnet rear z
    Vector2 flagTops{ 1.25f, 1.15f }; // Flag paint: top of the sides, top of the tail
};

// Models shared by every car
struct WeaponModelSet {
    Model turretBase{}, turretBarrel{};
    Model rocket{}, missile{}, microRocket{}, mine{};
    Model rocketPod[3]{}, missileRail[3]{}, orbitalPod[3]{}; // One per archetype: slim, standard, armoured
    Model hotPotato{}, vortexCore{}, ghostCore{}, strikeDish{};
    Model switchCore{}, empCoil{}, nitroRig{}, ramBlade{}, mineRack{}, mineHatch{}, flareBox{};
    Model weaponCrate{}, repairKit{};
    Model accessory[kAccessoryCount]{}, toast{}, popcorn{};  // 0 = none
};

// What a car looks like right now
struct CarDrawState {
    DmArchetype  arch = DmArchetype::ArmoredMuscle;
    LookCode     look = 0;
    Matrix       world{};
    float        wheelSpin = 0.0f, steerAngle = 0.0f, turretYaw = 0.0f, turretSpin = 0.0f;
    float        recoil    = 0.0f;               // 0..1 just after a shot
    DmWeaponKind weapon    = DmWeaponKind::None; // Secondary weapon mounted on the car
    int          ammo      = 0;                  // Rounds still visible in the launcher
    float        deploy    = 0.0f;               // 0 folded away .. 1 ready
    float        launchKick = 0.0f, launcherYaw = 0.0f, launcherRise = 0.0f, hatch = 0.0f;
    float        time      = 0.0f, sinceKill = 99.0f; // Accessories that move
    bool         cockpit   = false;              // Seen from inside: no roof, no turret
    bool         charred   = false;
    bool         farAway   = false;
    const VehicleVisualDamage* damage = nullptr;
};
class VehicleAssets {
public:
    void Build();
    void Unload();
    void ApplyShader(Shader shader);

    // Models of one car, sculpted the first time they are needed (needs the GL context)
    const VehicleModelSet& GetCar(DmArchetype arch, LookCode look) const;
    const WeaponModelSet&  Weapons() const { return weapons_; }

    void DrawCar(const CarDrawState& st, VehicleLayerHook hook = nullptr, void* hookUserData = nullptr) const;
    void DrawCarInk(const CarDrawState& st, Shader inkShader) const; // Inverted hull outline
    void DrawDetachedPart(DmArchetype arch, LookCode look, DetachedPartKind kind, const Matrix& world,
                          VehicleLayerHook hook = nullptr, void* hookUserData = nullptr) const;
    void DrawConvoyTruck(const Matrix& world) const;
    void DrawCivilian(bool isVan, const Matrix& world, Color bodyColor) const;
    void DrawDrone(const Matrix& world, float animTime) const;

private:
    struct CachedCar { VehicleModelSet set{}; uint32_t lastUse = 0; };
    mutable std::unordered_map<uint32_t, std::unique_ptr<CachedCar>> cars_;
    mutable uint32_t useClock_ = 0;
    WeaponModelSet   weapons_{};
    Model            civilSedan_{}, civilVan_{}, droneBody_{}, droneGlow_{}, convoyTruck_{};
    Shader           shader_{};
    bool             hasShader_ = false;

    template <typename F> static void ForEachModel(VehicleModelSet& s, F f);
    template <typename F> void ForEachShared(F f);
    template <typename D> void WalkCar(const VehicleModelSet& v, const CarDrawState& st, D draw) const;
};
} // namespace game
