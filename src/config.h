#pragma once

#include "raylib.h"
#include <cmath>
#include <cstdint>
#include <string>

namespace game {

inline constexpr const char* kGameTitle   = "APEX DEATHMATCH";
inline constexpr const char* kGameVersion = "3.11.1"; // First three numbers: GitHub adds the fourth one

// Online and LAN play are kept in the code but stay unreachable from the menu until new Epic identifiers are supplied
inline constexpr bool kMultiplayerEnabled = true;

// ============================================================================
// Core Enums
// ============================================================================

enum class SpeedUnit : int {
    KMH = 0,
    MPH = 1
};

enum class AIDifficulty : int {
    Easy   = 0,
    Normal = 1,
    Hard   = 2
};

enum class CameraMode : int {
    Chase      = 0,
    ChaseClose = 1,
    Cockpit    = 2
};

inline constexpr int kCameraModeCount = 3;

enum class VisualQuality : int {
    Standard  = 0, // Classic lightweight arcade sky & reflections
    Realistic = 1  // Enriched atmospheric sky, multi-layer clouds & Fresnel reflections
};


enum class AntiAliasing : int {
    MSAA = 0, // Multisample 4x rendered to a multisampled scene buffer, resolved before post-processing
    FXAA = 1, // Luma-based FXAA pass inside post-processing
    Off  = 2  // No anti-aliasing
};

inline constexpr int kAntiAliasingCount = 3;

enum class MusicMode : int {
    Auto    = 0, // Selection automatique selon le mode / circuit / heure
    Shuffle = 1, // Lecture aleatoire parmi les 40 pistes
    Loop    = 2, // Boucle sur la piste courante
    Manual  = 3  // Piste choisie manuellement (01..40)
};

inline constexpr int kMusicModeCount  = 4;
inline constexpr int kMusicTrackCount = 43;

enum class MusicCategory : int {
    MenuLobby       = 0, // 6 pistes (0..5)  : OutRun / Synthwave chaleureux
    ArcadeFm        = 1, // 12 pistes (6..17): FM Synth arcade energique
    NightUrban      = 2, // 8 pistes (18..25): Synthwave nocturne / Dreamwave
    Percussive      = 3, // 8 pistes (26..33): Electro-percussif sec et nerveux
    DarkSynth       = 4, // 6 pistes (34..39): Dark-Synth / Phonk leger
    DeathmatchCyber = 5  // 3 pistes (40..42): Dark-Synth / Industrial Cyberpunk (136..144 BPM)
};


// Deathmatch Cyberpunk enums
enum class DmWinFormat : int {
    TimeOnly     = 0,
    KillsOnly    = 1,
    TimeAndKills = 2
};

inline constexpr int kDmWinFormatCount = 3;

enum class DmAmbiance : int {
    CyberNight = 0,
    NeonRain   = 1,
    Dusk       = 2,
    Sunny      = 3,
    Dynamic    = 4  // The day goes by and showers come and go during the match
};

inline constexpr int kDmAmbianceCount = 5;

enum class DmCity : int {
    Neon     = 0,
    Miami    = 1, // Flat, sunny, beach, canals and Art deco
    HongKong = 2, // Hills, narrow streets, neon signs and container port
    TestGrid = 3  // Straight and flat, for the automatic tests only
};

inline constexpr int kDmCityCount = 3; // Offered to the player

inline DmAmbiance DmCityAmbiance(DmCity c) {
    return c == DmCity::Miami ? DmAmbiance::Sunny : (c == DmCity::HongKong ? DmAmbiance::NeonRain : DmAmbiance::CyberNight);
}

inline const char* DmCityLabel(DmCity c) {
    return c == DmCity::Miami ? "MIAMI" : (c == DmCity::HongKong ? "HONG KONG" : "NEON CITY");
}

// Graphics level: a shortcut that sets the five heavy options below at once
enum class GraphicsLevel : int { Performance = 0, Low, Medium, High, Ultra, Custom };
inline constexpr int kGraphicsLevelCount = 5; // Custom is only a result

struct GraphicsPreset {
    const char*   name;
    VisualQuality visualQuality;
    int           reflections; // 0 off, 1 light (close buildings, quarter definition), 2 full
    int           shadows;     // 0 off (dark disc under the cars), 1 light, 2 full
    int           cityDetail;  // 0..3: distance where the buildings become simpler
    int           renderScale; // % of the definition of the screen
    bool          lightMode;   // One finishing pass, furniture simplified at once
};

inline constexpr GraphicsPreset kGraphicsPresets[kGraphicsLevelCount] = {
    { "PERFORMANCE", VisualQuality::Standard, 0, 0, 0, 60, true },
    { "BAS",    VisualQuality::Standard,  0, 0, 0, 75, false },
    { "MOYEN",  VisualQuality::Realistic, 1, 1, 1, 85, false },
    { "ELEVE",  VisualQuality::Realistic, 1, 2, 2, 100, false },
    { "ULTRA",  VisualQuality::Realistic, 2, 2, 3, 100, false }
};

struct GraphicsParams {
    float lodDist[4]       = { 70.0f, 120.0f, 200.0f, 340.0f };  // Simplified buildings beyond this distance (m)
    float propLod[4]       = { 45.0f, 60.0f, 100.0f, 130.0f };    // Simplified trees and furniture
    float propDist         = 260.0f, propDistLight = 140.0f;     // Furniture no longer drawn
    float viewDist[4]      = { 480.0f, 640.0f, 900.0f, 900.0f };
    float lodDistRefl      = 130.0f;
    float reflDist[3]      = { 0.0f, 190.0f, 460.0f };
    int   farShadowPeriod  = 4;     // Far shadows drawn one frame out of four
    float farShadowJump    = 25.0f; // ...unless the camera jumps by more than this (m)
    int   scaleMin         = 50, scaleStep = 5;
    float autoLowerSec     = 0.6f;  // Automatic definition: too slow for this long, one step down
    float autoRaiseSec     = 5.0f;  // Comfortable for this long, one step up
};

enum class DmArchetype : int {
    Interceptor   = 0, // Ultra-rapide, agile, fragile
    ArmoredMuscle = 1, // Equilibree, drift lourd, polyvalente
    Juggernaut    = 2  // Tank blinde, ecrase tout au contact
};

inline constexpr int kDmArchetypeCount = 3;

enum class DmWeaponKind : uint8_t {
    None           = 0,
    Rockets        = 1,
    HomingMissiles = 2,
    Mines          = 3,
    Emp            = 4,
    NitroRam       = 5,
    SuperOrbital   = 6,
    Switch         = 7,
    OrbitalStrike  = 8,   // Carried by the armoured convoy only
    HotPotato      = 9,
    BlackHole      = 10,
    Ghost          = 11
};

inline constexpr int kDmWeaponKindCount = 12;

enum class AppState : int {
    Menu = 0,
    DeathmatchMenu,
    Garage,
    MultiplayerMenu,
    ServerBrowser,
    Lobby,
    Racing,
    Paused,
    Results
};

// ============================================================================
// Centralized Tunable Gameplay Parameters (no hidden magic numbers)
// ============================================================================

struct PhysicsParams {
    float fixedDt    = 1.0f / 120.0f; // 120 Hz fixed physics step
    float maxFrameDt = 0.05f;
};

// Continuous audio layers (rain and wet asphalt)
struct WeatherParams {
    float rainAmbientGain = 0.13f;
    float wetTireRollGain = 0.17f;
};

struct DayNightParams {
    float nightHour            = 22.8f;
    float streetLightRange     = 44.0f;   // Lamp pool radius (m)
    float headlightRoadRange   = 165.0f;  // Player headlights: reach (m) and exponential falloff
    float headlightSpillRange  = 150.0f;
    float headlightRoadDecay   = 0.0175f;
    float headlightSpillDecay  = 0.0215f;
};

struct SkyCelestialParams {
    float skyDomeRadius      = 2800.0f;
    float farClipPlane       = 3800.0f;
    float sunDiscOuterCos    = 0.9972f;
    float sunDiscInnerCos    = 0.9988f;
    float sunDiscIntensity   = 1.75f;
    float sunCoronaIntensity = 0.72f;
    float moonPhase          = 0.78f;   // 0.5 = half, 1.0 = full
    float moonDiscOuterCos   = 0.9976f;
    float moonDiscInnerCos   = 0.9989f;
    float moonDiscIntensity  = 1.48f;
    float moonEarthshine     = 0.16f;
    float moonHaloIntensity  = 0.26f;
    float starPoleY          = 0.72f;
    float starPoleZ          = 0.69f;
    float starPhaseOffsetRad = 0.45f;
    float starBrightness     = 1.35f;
    float milkyWayStrength   = 0.13f;
    float cloudOcclStrength  = 0.92f;
};

// Optional stylized rendering: Cel-Shading, ink outlines, halftone, micro-relief & post-processing
struct CelShadingParams {
    float specEdge          = 0.93f;   // Crisp bodywork specular smoothstep start
    float specStrength      = 0.85f;   // Crisp specular highlight strength
    float halftoneScale     = 7.5f;    // Screen-space halftone cell size (px)
    float halftoneStrength  = 0.42f;   // Darkness of halftone dots / hatching in shadow zones
    float inkThickness      = 0.040f;  // Base inverted-hull outline thickness (m)
    float inkDistRef        = 14.0f;   // Distance where ink thickness scale = 1.0 (m)
    float inkMinScale       = 0.45f;   // Min thickness scale (close camera)
    float inkMaxScale       = 2.20f;   // Max thickness scale (far)
    float inkFadeStart      = 70.0f;   // Outline starts fading with distance (m)
    float inkFadeEnd        = 230.0f;  // Outline fully faded (m)
    // Coloured outline of the opponents, always on: about 4 pixels wide at every distance
    float rivalThickness    = 0.070f;
    float rivalMinScale     = 0.55f;
    float rivalMaxScale     = 20.0f;
    float rivalFadeStart    = 260.0f;
    float rivalFadeEnd      = 320.0f;
    float inkAlpha          = 0.92f;   // Anthracite outline opacity
    unsigned char inkR      = 30;      // Anthracite ink color
    unsigned char inkG      = 32;
    unsigned char inkB      = 40;
};

struct PostFxParams {
    float bloomThreshold    = 0.86f;   // Bright pass threshold on scene output luminance
    float bloomKnee         = 0.18f;   // Soft knee width
    float bloomIntensity    = 0.28f;   // Subtle additive bloom strength
    int   bloomDivisor      = 4;       // Bloom buffer downscale factor
    int   msaaSamples       = 4;       // MSAA sample count for the multisampled scene buffer
    float exposure          = 1.00f;   // Post-process gain (ACES already applied once in kArcadeFS)
    float saturation        = 1.00f;   // Base color grading saturation (neutral)
    float vignetteBase      = 0.10f;   // Constant subtle vignette
    float vignetteBoost     = 0.16f;   // Extra vignette at high speed / slipstream
    float chromaBase        = 0.15f;   // Base chromatic aberration (px)
    float chromaBoost       = 1.15f;   // Extra chromatic aberration at high speed / slipstream
    float speedFxStart      = 0.72f;   // Speed fraction where vignette/CA boost starts
};

struct MusicParams {
    float crossfadeSec     = 2.0f;  // Equal-power crossfade between tracks (s)
    float masterHeadroom   = 0.44f; // Mix headroom so music blends with engine & SFX
    float menuVolumeScale  = 0.95f;
    float pauseVolumeScale = 0.52f;
    float toastDurationSec = 3.4f;  // Track title toast duration (s)
};

// Control sensitivity, deadzone & default keys
// Codes: 1..511 = keyboard key, 1000 + n = mouse button, 2000 + n = gamepad button (triggers included), 0 = nothing
inline constexpr int kMouseCode = 1000;
inline constexpr int kPadCode   = 2000;

enum class GameAction : int {
    Throttle = 0, Brake, SteerLeft, SteerRight, Handbrake, Nitro, FirePrimary, FireSecondary, Flares, Camera, LookBack, Reset, NextTrack, Pause, Scores, Horn, Talk, CutMic, Count
};
inline constexpr int kActionCount = static_cast<int>(GameAction::Count);

struct ControlBinding {
    int key[2] = { 0, 0 }; // Keyboard or mouse, two possibilities
    int pad    = 0;        // Gamepad; the left stick always steers
    int& Slot(int column)       { return column < 2 ? key[column] : pad; }
    int  Slot(int column) const { return column < 2 ? key[column] : pad; }
};

// Reset and next track are automatic or in the pause menu since 3.8: they only keep a key if the player gives them one
struct ActionSpec {
    const char*    id;    // Name in config.ini
    const char*    label;
    ControlBinding def;
};

inline const ActionSpec kActions[kActionCount] = {
    { "throttle",  "Accelerer",              { { KEY_UP,    KEY_W }, kPadCode + GAMEPAD_BUTTON_RIGHT_TRIGGER_2 } },
    { "brake",     "Freiner / reculer",      { { KEY_DOWN,  KEY_S }, kPadCode + GAMEPAD_BUTTON_LEFT_TRIGGER_2 } },
    { "left",      "Tourner a gauche",       { { KEY_LEFT,  KEY_A }, kPadCode + GAMEPAD_BUTTON_LEFT_FACE_LEFT } },
    { "right",     "Tourner a droite",       { { KEY_RIGHT, KEY_D }, kPadCode + GAMEPAD_BUTTON_LEFT_FACE_RIGHT } },
    { "handbrake", "Frein a main",           { { KEY_SPACE, 0 },     kPadCode + GAMEPAD_BUTTON_RIGHT_FACE_LEFT } },
    { "nitro",     "Nitro",                  { { KEY_LEFT_SHIFT, 0 }, kPadCode + GAMEPAD_BUTTON_RIGHT_FACE_DOWN } },
    { "fire1",     "Gatling",                { { kMouseCode + MOUSE_BUTTON_LEFT, KEY_LEFT_CONTROL }, kPadCode + GAMEPAD_BUTTON_RIGHT_TRIGGER_1 } },
    { "fire2",     "Arme speciale",          { { kMouseCode + MOUSE_BUTTON_RIGHT, KEY_E }, kPadCode + GAMEPAD_BUTTON_LEFT_TRIGGER_1 } },
    { "flares",    "Leurres",                { { KEY_F, 0 },         kPadCode + GAMEPAD_BUTTON_RIGHT_FACE_RIGHT } },
    { "camera",    "Changer de camera",      { { KEY_C, 0 },         kPadCode + GAMEPAD_BUTTON_RIGHT_FACE_UP } },
    { "lookback",  "Regarder derriere",      { { KEY_V, 0 },         kPadCode + GAMEPAD_BUTTON_LEFT_THUMB } },
    { "reset",     "Replacer la voiture",    { { 0, 0 },             0 } },
    { "nexttrack", "Musique suivante",       { { 0, 0 },             0 } },
    { "pause",     "Pause",                  { { KEY_P, 0 },         kPadCode + GAMEPAD_BUTTON_MIDDLE_RIGHT } },
    { "scores",    "Voir le classement",     { { KEY_TAB, 0 },       kPadCode + GAMEPAD_BUTTON_MIDDLE_LEFT } },
    { "horn",      "Klaxon",                 { { KEY_H, 0 },         kPadCode + GAMEPAD_BUTTON_LEFT_FACE_UP } },
    { "talk",      "Parler (voix)",          { { KEY_T, 0 },         kPadCode + GAMEPAD_BUTTON_RIGHT_THUMB } },
    { "cutmic",    "Couper le micro",        { { KEY_N, 0 },         0 } }
};

struct ControlParams {
    float kbSteerSensMin  = 0.60f;
    float kbSteerSensMax  = 1.50f;
    float kbSteerSensStep = 0.10f;
    float gpSteerSensMin  = 0.60f;
    float gpSteerSensMax  = 1.50f;
    float gpSteerSensStep = 0.10f;
    float gpDeadzoneMin   = 0.08f;
    float gpDeadzoneMax   = 0.28f;
    float gpDeadzoneStep  = 0.02f;

};

struct ProximityRadarParams {
    float detectRangeM = 14.0f; // Cars closer than this light up a directional sector
    float dangerRangeM = 7.0f;  // Red instead of yellow below this distance
    float radiusPx     = 34.0f;
};

// Bending, flutter and loss of the detachable car parts
struct VisualDamageParams {
    float tier2BendThresh   = 0.28f;
    float tier3DetachThresh = 0.74f;
    float maxBendAngleRad   = 0.30f;
    float vibrationAmpRad   = 0.072f;
};

// Centralized Deathmatch Cyberpunk parameters (all gameplay constants in one place)
struct DmArchetypeSpec {
    const char* name;
    const char* trait;
    float maxHp;
    float topSpeed;      // m/s
    float accel;         // m/s^2
    float brakeDecel;    // m/s^2
    float mass;          // Collision impulse weight
    float baseRamDmg;    // Base ramming damage
    float turnRate;      // rad/s
    float lateralGrip;   // Normal lateral damping
    float driftGrip;     // Drift lateral damping
    float statSpeed;     // 0..1 UI bar
    float statArmor;     // 0..1 UI bar
    float statRam;       // 0..1 UI bar
    float statHandling;  // 0..1 UI bar
    // What makes each car different besides its weight
    float nitroGain;     // Speed at which the nitro gauge fills
    float gatlingCool;   // Speed at which the cannon cools down
    float flaresCooldown;
    float rearDmgMult;   // Weak point: damage received from behind
    const char* ability; // Triggered by the nitro once charged
    float abilityCooldown;
};

// Bots, by difficulty (Easy, Normal, Hard)
struct DmBotSkill {
    float reaction;    // Seconds between seeing a target and the first bullet
    float settle;      // Seconds for the aim to tighten
    float startError;  // Aiming error of the first bullets, then of the last ones (m at 45 m)
    float endError;
    float lockTime;    // Homing missiles
    int   maxOnHuman;  // Bots allowed to shoot at the same human player
};

// How far a sound carries: full strength up to the first distance, silence from the second on (m)
struct SoundReach { float full = 12.0f, none = 160.0f; };

// The ears: what distance and direction do to a sound
struct AudioParams {
    float dullFrom    = 0.25f;   // Share of the reach where a sound starts to lose its edge...
    float dullFull    = 0.75f;   // ...and where only the muffled version is left
    float farCutoffHz = 900.0f;  // Muffled version: nothing sharp above this
    float farBoost    = 1.5f;
    float panWidth    = 0.42f;   // 0.5 would empty one ear completely
    float panNear     = 6.0f;    // Closer than this, both ears hear it (m)
    float mineBeep    = 0.30f;   // Volume of the discreet mine warning
};

struct DeathmatchParams {
    // 3 Carmageddon / Quarantine archetypes
    DmArchetypeSpec archetypes[kDmArchetypeCount] = {
        { "INTERCEPTOR",    "Nitro +40 %, leurres rapides, fragile",     110.0f, 61.0f, 28.0f, 48.0f, 0.95f, 24.0f, 2.75f, 10.6f, 3.6f, 1.00f, 0.55f, 0.45f, 1.00f, 1.40f, 1.00f,  9.0f, 1.0f, "LAME",      14.0f },
        { "MUSCLE BLINDEE", "Gatling refroidie 30 % plus vite",          150.0f, 55.0f, 25.0f, 44.0f, 1.15f, 35.0f, 2.45f,  9.2f, 2.9f, 0.86f, 0.76f, 0.70f, 0.84f, 1.00f, 1.30f, 12.0f, 1.0f, "HARPON",    13.0f },
        { "JUGGERNAUT",     "Blindage lourd, point faible a l'arriere",  190.0f, 45.0f, 19.0f, 40.0f, 1.45f, 42.0f, 2.15f,  8.4f, 3.2f, 0.58f, 1.00f, 1.00f, 0.62f, 1.00f, 1.00f, 12.0f, 1.5f, "BULLDOZER", 15.0f }
    };
    DmBotSkill bots[3] = {
        { 0.95f, 2.4f, 5.2f, 2.60f, 2.1f, 1 },
        { 0.60f, 1.5f, 4.2f, 1.55f, 1.5f, 2 },
        { 0.40f, 1.0f, 3.4f, 0.95f, 1.1f, 2 }
    };

    float hornPause            = 1.6f;   // Seconds between two uses of the horn
    float anthemPause          = 2.4f;   // More for an anthem, which lasts 2 to 3 s
    // How far the sounds of the fight carry: full strength up to the first distance, nothing after the second (m)
    SoundReach reachSmall      { 12.0f, 70.0f };   // Mines, decoys, charges, bodywork
    SoundReach reachHorn       { 12.0f, 110.0f };
    SoundReach reachShot       { 12.0f, 160.0f };
    SoundReach reachBlast      { 20.0f, 260.0f };
    SoundReach reachCollapse   { 40.0f, 400.0f };

    // City grid geometry (9x9 blocks, 120m per block including 24m avenue -> 1080m x 1080m)
    int   gridBlocks           = 9;
    float blockSize            = 120.0f;
    float avenueWidth          = 24.0f;
    float arenaHalfExtent      = 540.0f; // 9 * 120 * 0.5
    float cityEdgeInset        = 100.0f; // The city limit comes in by up to this much from its full extent (m)
    float cityEdgeBend[3]      = { 30.0f, 20.0f, 8.0f }; // Slow, medium and quick waves of the ring road and of everything outside it (m)
    float ringRoadRadius       = 420.0f; // Above the outermost avenue, 1 block inside the arena edge
    float ringRoadY            = 10.5f;  // Level +1
    float ringRoadHalfWidth    = 10.5f;
    float tunnelY              = -7.5f;  // Level -1
    float tunnelHalfWidth      = 10.0f;
    float tunnelClearance      = 6.2f;
    float tunnelFlatHalf       = 205.0f; // Flat tunnel floor spans |coord| <= 205
    float tunnelTopCoord       = 290.0f; // Access trench reaches street level here
    float surfaceStepUp        = 1.4f;   // Highest ledge a car may climb onto in one step (m)
    float spatialCellSize      = 40.0f;

    // Destructible buildings
    float buildingMedHp        = 100.0f;
    float buildingTallHp       = 180.0f;
    float buildingTallThreshH  = 45.0f;
    float collapseDur          = 3.4f;
    float trembleMinSec        = 2.0f;   // A beaten building shakes for a while before it falls
    float trembleMaxSec        = 3.5f;
    float collapseCrushStart   = 0.5f;
    float collapseCrushEnd     = 3.0f;
    float collapseLandStart    = 1.7f;   // The top of the building reaches the street
    float collapseCrushPad     = 4.0f;
    float collapseCrushDmg     = 150.0f;
    float rubbleHeight         = 2.2f;   // Above the ground right below: the heap follows the slope
    float rubbleSkirt          = 1.2f;   // Its rim goes that deep into the ground
    float rubbleSightMult      = 1.25f;  // Shots and sight: height of the heap with the slabs standing in it
    float railSightHeight      = 0.85f;  // Shots and sight: guardrails of the ring road and of its slip roads

    // Explosive props (chain reactions)
    float propHp               = 25.0f;
    float propFuseDelay        = 0.15f;
    float propChainDelay       = 0.22f;
    float propBlastRadius      = 12.0f;
    float propBlastCarDmg      = 85.0f;
    float propBlastBldgDmg     = 180.0f;

    // Civilian traffic & security drones
    int   civilCount           = 8;
    float civilSpeedMin        = 18.0f;
    float civilSpeedMax        = 25.0f;
    float civilHp              = 35.0f;
    float civilCrushMinSpeed   = 35.0f;
    int   droneCount           = 4;
    float droneHeightY         = 3.5f;
    float droneSpeed           = 22.0f;
    float droneHp              = 25.0f;
    float trafficRespawnSec    = 12.0f;
    int   trafficKillPts       = 15;
    float trafficKillHeal      = 10.0f;
    float trafficKillCoolPct   = 20.0f;

    // Primary weapon: Gatling + Semi-Aimbot
    float gatlingRateHz        = 14.0f;
    float gatlingCooldown      = 1.0f / 14.0f;
    float gatlingCarDmg        = 3.0f;   // Point blank TTK: 2.6 s / 3.5 s / 4.5 s (Interceptor / Muscle / Juggernaut, 3 s from behind)
    float gatlingFalloffStart  = 35.0f;  // Full damage up to this distance (m)...
    float gatlingFarDmgFrac    = 0.50f;  // ...then linear loss down to this share at maximum range
    float gatlingTrafficDmg    = 6.0f;
    float gatlingBldgDmg       = 8.0f;    // Pumps, tankers, transformers
    // Buildings: seconds of continuous fire to bring one down
    float gatlingBldgLowSec    = 3.0f;
    float gatlingBldgMedSec    = 3.5f;
    float gatlingBldgTallSec   = 4.0f;
    // Facades
    int   facadeHoles          = 16;      // Marks per building (size of the array in the shader)
    float facadeBulletHole     = 0.42f;   // Radius of the first bullet, wider when the next ones land there
    float facadeHoleMax        = 3.4f;
    float facadeFxDist         = 130.0f;  // Shards
    float facadeFireDist       = 230.0f;  // Fire and smoke of the gutted buildings
    float facadeDamagedFrac    = 0.66f;   // Health left
    float facadeGuttedFrac     = 0.33f;
    float facadeCarMinSpeed    = 22.0f;   // Car thrown into a wall
    float facadeCarDmg         = 1.3f;    // Per m/s above that speed
    float aiWallRest           = 11.0f;    // Bots without a target shoot at the buildings: seconds between two of them
    float aiWallHold           = 5.5f;
    float aiWallClear          = 30.0f;    // Not a building with a car hidden that close behind it (m)
    int   bitsMaxHigh          = 340;    // Pieces of cars and buildings lying around
    int   bitsMaxLow           = 90;
    float bitsLife             = 17.0f;
    float wreckLife            = 18.0f;
    int   debrisMaxHigh        = 260;
    int   debrisMaxLow         = 120;
    float gatlingHeatPerSec    = 24.0f;  // 4.2 s of continuous fire: a tall building, never a Juggernaut from the front
    float gatlingCoolPerSec    = 45.0f;  // 2.3 s from full: releasing in time always beats overheating
    float gatlingOverheatLock  = 3.0f;
    float gatlingRange         = 90.0f;
    float gatlingConeCos       = 0.9510565f; // cos(18 deg)
    float gatlingSpreadM       = 0.4f;
    float bulletHitShake       = 0.17f;  // Camera shake when the player takes a bullet (0..1)

    // Countermeasures: Flares
    float botFlaresSec         = 1.0f;   // Bots only: how long before the impact they react, more or less
    float flaresReturnSec      = 0.5f;   // Released this close to the impact: the missile goes back to the car that fired it
    int   flaresCount          = 8;
    float flaresLife           = 1.2f;
    float flaresBreakRadius    = 200.0f; // Any missile on its way: pressing as soon as the alert shows must work

    // Secondary weapons
    int   rocketAmmo           = 4;
    float rocketDirectDmg      = 100.0f;     // Two direct hits for every car, the Juggernaut included
    float rocketSplashDmg      = 55.0f;
    float rocketSplashRadius   = 9.0f;
    float rocketBldgDmg        = 165.0f;
    float rocketSpeed          = 111.0f;     // 400 km/h: can be followed with the eyes
    float rocketCooldown       = 0.4f;

    int   missileAmmo          = 2;
    float missileDirectDmg     = 105.0f;
    float missileSplashDmg     = 60.0f;
    float missileSplashRadius  = 8.0f;
    float missileBldgDmg       = 120.0f;
    float missileSpeed         = 75.0f;      // 270 km/h: 2.3 s to react from the longest range
    float missileTurnRate      = 0.9f;       // rad/s: a hard turn at the last moment throws it off
    float missileLife          = 8.0f;       // Long enough to catch a car running straight ahead
    float missileLockTime      = 0.85f;
    float missileLockRange     = 170.0f;
    float missileLockConeCos   = 0.9271839f; // cos(22 deg). Bots only: the player locks anything visible on the screen

    int   mineAmmo             = 3;
    float mineDirectDmg        = 90.0f;
    float mineSplashDmg        = 55.0f;
    float mineSplashRadius     = 7.0f;
    float mineBldgDmg          = 90.0f;
    float mineArmDelay         = 0.8f;
    float mineLife             = 35.0f;
    float mineTriggerRadius    = 3.8f;
    float mineSeenAt           = 150.0f;     // The red light above it shows from here (m)
    float mineLightHeight      = 4.6f;
    float mineWarnSec          = 2.0f;       // Beeps only for a mine that the car reaches within this time...
    float mineWarnMargin       = 0.8f;       // ...or misses by less than this (m)
    int   mineMaxActive        = 16;

    int   empAmmo              = 1;
    float empDmg               = 20.0f;
    float empRadius            = 22.0f;
    float empDuration          = 3.0f;
    float empSpeedCapFrac      = 0.35f;

    int   nitroRamAmmo         = 1;
    float nitroRamImpactDmg    = 95.0f;
    float nitroRamSplashDmg    = 30.0f;
    float nitroRamSplashRadius = 5.0f;
    float nitroRamBldgDmg      = 90.0f;
    float nitroRamDuration     = 3.5f;
    float nitroRamSpeedMult    = 1.45f;
    float nitroRamKnockback    = 28.0f;

    // Orbital mortar: shells that climb, pick a car each, follow it, then fall where they last aimed
    int   mortarShells         = 6;
    float mortarInterval       = 0.25f;
    float mortarRange          = 250.0f; // Around the car that fires
    float mortarHeight         = 60.0f;
    float mortarLean           = 8.0f;   // Metres forward during the climb
    float mortarRiseSec        = 0.9f;
    float mortarFollowSec      = 0.8f;
    float mortarFrozenSec      = 0.7f;   // Before the impact: time left to get out of the circle
    float mortarTurn           = 160.0f; // m/s at which the aim slides to its new place
    float mortarMissBy         = 18.0f;  // Off a car that dropped flares
    float mortarKillRadius     = 5.0f;   // Any vehicle is destroyed inside
    float mortarSplashRadius   = 10.0f;
    float mortarKillDmg        = 9999.0f;
    float mortarNearDmg        = 60.0f;  // From the edge of the first circle to the edge of the second one
    float mortarFarDmg         = 20.0f;
    float mortarBldgDmg        = 65.0f;  // A medium building takes two shells, a tower three
    float mortarBotSees[3]     = { 0.25f, 0.40f, 0.60f }; // Easy, normal, hard: chance that a bot sees the shell coming...
    float mortarBotReact[3]    = { 0.45f, 0.30f, 0.15f }; // ...and how long it takes to react

    int   switchAmmo           = 1;
    float switchKillSec        = 3.0f;   // The other car dies this soon after the exchange: the kill goes to the one who asked for it

    // Orbital strike: circles announced on the whole map, then columns of fire one after the other
    int   strikeZones          = 12;
    int   strikeOnCars         = 6;      // Of those, around opponents drawn at random
    float strikeAround         = 10.0f;  // Off the place where the car would be at the impact
    float strikeLeadMin        = 0.70f;  // Share of the way it has the time to drive before the impact
    float strikeLeadMax        = 1.0f;
    float strikeRadius         = 15.0f;
    float strikeGap            = 4.0f;   // Between two circles
    float strikeWarnSec        = 2.5f;
    float strikeSpreadSec      = 1.5f;   // From the first impact to the last one
    float strikeClearSec       = 2.4f;   // The sky clears again
    float strikeDmg            = 150.0f; // Inside the circle, nothing at all outside
    float strikeBotSees[3]     = { 0.35f, 0.55f, 0.75f }; // Easy, normal, hard: how many bots notice the circles...
    float strikeBotReact[3]    = { 1.5f, 1.2f, 0.9f };    // ...and after how long
    int   strikeMaxFalls       = 3;      // Buildings brought down
    // Hot potato
    float potatoSec            = 8.0f;
    float potatoRange          = 60.0f;
    float potatoTouch          = 4.8f;   // Between the centres of two cars
    float potatoRestSec        = 1.0f;   // Before it can be handed over again
    float potatoMinLeft        = 0.8f;
    float potatoDmg            = 400.0f; // Nobody survives it
    float potatoSplashRadius   = 10.0f;
    float potatoSplashDmg      = 60.0f;
    float potatoBldgDmg        = 90.0f;
    // Black hole
    float vortexSec            = 3.0f;
    float vortexRadius         = 30.0f;
    float vortexThrow          = 45.0f;
    float vortexMinThrow       = 14.0f;
    float vortexMaxThrow       = 65.0f;
    float vortexPullFar        = 26.0f;  // m/s2 on the rim, then at the heart
    float vortexPullNear       = 85.0f;
    float vortexDrag           = 2.2f;
    float vortexBlastRadius    = 14.0f;
    float vortexDmg            = 130.0f;
    float vortexBldgDmg        = 120.0f;
    // Ghost
    float ghostSec             = 8.0f;
    float ghostSeenDist        = 18.0f;  // Bots still notice it this close
    // Chances of the weapon pads
    float padChance[12]        = { 0.0f, 26.0f, 18.0f, 17.0f, 12.0f, 12.0f, 0.0f, 5.0f, 0.0f, 4.0f, 3.0f, 3.0f };

    // Pads & wreck orbs
    int   weaponPadCount       = 14;
    float weaponPadCooldown    = 10.0f;
    int   repairPadCount       = 6;
    float repairPadCooldown    = 15.0f;
    float repairHeal           = 80.0f;  // HP, the same for every car: repair pads and orbital drop
    float wreckOrbLife         = 12.0f;
    float wreckOrbHeal         = 40.0f;

    // Dynamic city events & Most Wanted
    float cityEventInterval    = 60.0f;
    float cityEventFirst       = 45.0f;
    // Orbital strike: convoy or golden tanker, drawn at random. Between two city events, twice in a match of 5 minutes
    float carrierFirst         = 75.0f;
    float carrierInterval      = 120.0f;
    float carrierSeenDist      = 170.0f; // Bots go for it only once they see it,
    float carrierMemorySec     = 4.0f;   // and forget it that long after losing sight of it
    float carrierKeepAway      = 40.0f;  // They shoot at the tanker from outside its blast
    float carrierTankerMult    = 2.0f;   // Golden tanker: twice as tough as the ordinary one
    // Armoured convoy: three vehicles in a row, the truck in the middle carries the super weapon
    float convoyHp             = 260.0f; // 3.1 s of cannon or 3 rockets
    float convoySpeed          = 17.0f;
    float convoyGap            = 11.5f;
    float convoyLife           = 70.0f;
    float convoyCrashDmg       = 45.0f;
    int   ptsConvoy            = 60;
    // Earthquake
    float quakeWarnSec         = 5.0f;
    float quakeRadius          = 85.0f;
    int   quakeBuildings       = 7;
    float quakeStepSec         = 0.55f;  // Between two buildings
    // Nitro for everybody
    float overdriveSec         = 20.0f;
    float blackoutDuration     = 25.0f;
    float blackoutFadeIn       = 3.0f;   // The lights die one district after the other...
    float blackoutFadeOut      = 4.0f;   // ...and come back the same way
    // Dynamic mode: one full day, showers on their own rhythm (seconds)
    float hillMaxGrade         = 0.17f;   // Steepest street of the hilly cities (17 %)
    float neonHillChance       = 0.40f;   // Neon City: share of the plans built on hills
    float neonCanalChance      = 0.70f;   // Neon City: share of the flat plans crossed by canals
    float skyCycleSec          = 240.0f;
    float rainPeriodSec        = 165.0f;
    float rainDurationSec      = 58.0f;
    float rainFadeSec          = 13.0f;
    float rainDrySec           = 30.0f;  // The streets stay wet a little longer
    // End of a match: the city keeps living in slow motion until the scores
    float endSlowMo            = 0.30f;
    float endDelaySec          = 3.4f;
    float endFadeSec           = 0.45f;
    float orbitalBeamHeight    = 80.0f;
    int   mostWantedMinKills   = 3;
    int   mostWantedMinStreak  = 3;

    // Respawn, killcam & Overtime
    float killcamDuration      = 2.5f;
    float killcamWreckPhase    = 1.2f;
    float killcamSlowMoScale   = 0.45f;
    float respawnDelay         = 3.0f;
    float spawnInvulnDur       = 2.5f;
    float countdownSec         = 3.0f;   // Before the first start only
    float countdownMaxWait     = 15.0f;  // Online: the host waits for the slowest machine, not for ever
    float minRespawnDist       = 90.0f;
    float respawnMoveDist      = 130.0f; // Never back to the place of the wreck
    // HUD
    float nameplateRange       = 60.0f;  // Names of the cars around; the target keeps its own at any distance
    float mapRangeSlow         = 95.0f;  // Radar: half-width shown when stopped / at top speed (m)
    float mapRangeFast         = 340.0f;
    float mapLevelGap          = 5.0f;   // Up / down triangles beyond this height difference (m)
    float pickupToastSec       = 2.8f;
    //
    float overtimeStartRadius  = 550.0f;
    float overtimeEndRadius    = 140.0f;
    float overtimeShrinkDur    = 45.0f;
    float overtimeDmgPerSec    = 18.0f;

    // Functional damage (when dmFunctionalDamage == true)
    float funcEngineThresh     = 0.55f;
    float funcEngineVmaxLoss   = 0.15f;
    float funcRearThresh       = 0.55f;
    float funcRearGripLoss     = 0.18f;

    // Crashes, anti-stuck reset & combat AI
    float wallDmgMinSpeed      = 26.0f;  // Impact speed into a wall that starts to hurt (m/s)
    float wallDmgScale         = 0.55f;  // HP lost per m/s above that speed
    float propCrashSpeed       = 14.0f;  // Impact speed that sets off an explosive prop (m/s)
    float carRadius            = 1.9f;
    float wallSlideOut         = 9.0f;   // Speed at which a car overlapping a solid slides out of it (m/s)
    float pinnedResetSec       = 2.6f;   // Pinned against a wall with the throttle on: put back on the road
    float stuckResetSec        = 3.2f;   // The same without any wall
    float empChargeSec         = 0.32f;  // The coil loads up before the wave
    // Abilities triggered by the nitro
    float bladeMinSpeed        = 38.9f;  // Interceptor: 140 km/h, slides under the other car and flips it
    float bladeDmg             = 20.0f;
    float flipSec              = 1.5f;
    float abilityImmuneSec     = 8.0f;   // A car just flipped or hooked is left alone
    float hookRange            = 48.0f;  // Muscle: harpoon
    float hookConeCos          = -0.20f; // Everything but the rear: a car passing by is caught
    float hookBotConeCos       = 0.940f; // Bots have to aim (20 deg)
    float hookArmSec           = 1.5f;   // Once asked for, the harpoon waits this long for a car within reach
    float hookBreakMult        = 2.2f;   // Length of the cable before it breaks, in ranges
    float hookSec              = 2.5f;
    float hookReelPerSec       = 7.0f;   // The cable gets shorter
    float hookMinLen           = 9.0f;
    float hookWallMinSpeed     = 11.0f;  // Swung into a wall
    float hookWallDmg          = 1.7f;   // HP per m/s above that speed
    // Deadly slam: a car pushed into a wall by another one
    float slamWindowSec        = 1.3f;   // Time between the push and the wall
    float slamPushSpeed        = 6.0f;   // Closing speed that counts as a push
    float slamMinSpeed         = 9.0f;   // Speed into the wall that starts to hurt (m/s)
    float slamBaseDmg          = 14.0f;
    float slamDmgPerMs         = 3.2f;
    float slamMaxDmg           = 75.0f;
    float bulldozeSec          = 3.0f;   // Juggernaut: through the buildings
    float bulldozeMinSpeed     = 15.0f;
    float botTellSec           = 0.5f;   // Bots show what they are about to do
    float botAbilityPause      = 1.6f;   // and use it less often
    float canalDmg             = 35.0f;  // Falling into a canal
    float resetCooldown        = 5.0f;
    float aiCornerSpeed        = 22.0f;  // Bot speed in a 90 degree corner (m/s)
    float aiWaypointRadius     = 14.0f;
    float aiBurstMin           = 0.45f;  // Bot gatling bursts and pauses, drawn at random (s)
    float aiBurstMax           = 1.35f;
    float aiPauseMin           = 0.45f;
    float aiPauseMax           = 1.25f;
    float aiSteerRate          = 5.5f;   // Full lock in 1 / rate seconds: hands on a wheel
    float aiLane               = 2.6f;   // A bot never drives exactly in the middle of the road (m)
    float aiFlank              = 9.0f;   // Attacks pass beside the target instead of ramming its centre (m)

    // Nitro: gauge from 0 to 1
    float nitroStart           = 0.60f;
    float nitroDrainPerSec     = 0.36f;  // Full gauge: 2.8 s
    float nitroRegenPerSec     = 0.022f;
    float nitroMinStart        = 0.06f;
    float nitroSpeedMult       = 1.24f;
    float nitroAccelMult       = 1.70f;
    float nitroKill            = 0.30f;  // Given by a kill
    // Near misses: the closer and the faster, the more nitro
    float nearMissMinSpeed     = 24.0f;
    float nearMissCarGap       = 1.7f;   // Free space between the bodies (m)
    float nearMissWallGap      = 1.0f;
    float nearMissCarNitro     = 0.16f;
    float nearMissWallPerSec   = 0.20f;  // Skimming along a wall, per second
    float nearMissCooldown     = 0.9f;
    // A long drift fills the gauge too
    float driftMinSpeed        = 17.0f;
    float driftMinAmount       = 0.30f;
    float driftDelay           = 0.45f;  // Just touching the handbrake gives nothing
    float driftNitroPerSec     = 0.20f;  // More and more, up to
    float driftNitroMax        = 0.36f;

    // Pedestrians
    int   pedCount             = 240;
    float pedWalkSpeed         = 1.5f;
    float pedRunSpeed          = 6.2f;
    float pedFearRadius        = 24.0f;  // A car heading for them from this distance (m)
    float pedHitMinSpeed       = 6.0f;
    float pedRespawnSec        = 14.0f;
    int   ptsPed               = 5;
    int   skewerMax            = 8;      // Pedestrians on the spikes of one car
    float skewerMultStep       = 0.25f;  // Points multiplier: +25 % each
    float skewerShake          = 15.0f;  // Shock that throws them off (m/s)

    // Collapses
    float collapseFallSpread   = 0.75f;  // Crush zone towards the fall, in heights of the building
    float collapseNeighbourDmg = 190.0f; // Damage of a falling tower to the buildings it lands on
    int   collapseChainMax     = 5;

    // Construction cranes and their wrecking balls
    float craneCableHp         = 30.0f;
    float craneBallDmg         = 160.0f;
    float craneBallRadius      = 2.4f;
    float craneRepairSec       = 45.0f;

    // Mad tanker
    float tankerHp             = 90.0f;
    float tankerSpeed          = 21.0f;
    float tankerFirstSec       = 50.0f;  // First one, then
    float tankerPeriodSec      = 100.0f;
    float tankerLife           = 60.0f;
    float tankerBlastRadius    = 27.0f;
    float tankerBlastDmg       = 190.0f;
    float tankerBlastBldgDmg   = 345.0f;
    int   ptsTanker            = 60;

    // Scoring & assists
    int   ptsKill              = 100;
    int   ptsMostWanted        = 200;
    int   ptsEnvironmental     = 150;
    int   ptsRamKill           = 125;
    int   ptsAssist            = 40;
    float assistMinDmg         = 15.0f;
    float assistWindowSec      = 8.0f;
    int   ptsMultiOrRevenge    = 50;
    float multiKillWindowSec   = 6.0f;
    int   ptsSuicide           = -50;
    int   awardXpBonus         = 50;

    // Juice
    float hitstopKillSec       = 0.035f;
    float hitstopCollapseSec   = 0.040f;
    float shakeMaxDist         = 90.0f;
};

inline constexpr int kLookSpikes = 0x10000;
inline constexpr int kLookBodyShift = 17;       // Bits 17 and 18: silhouette (0 = the one from before 3.10)
inline constexpr int kLookBodyCount = 4;
inline constexpr int kLookBodyMask  = (kLookBodyCount - 1) << kLookBodyShift;
inline constexpr int kLookShapeMask = 0xFFFF | kLookSpikes | kLookBodyMask; // What the models depend on
// What can be unlocked while playing (profile.h). 0 = the free one, or nothing for the accessories
inline constexpr int kPaintCount = 14, kHornCount = 14, kKillFxCount = 13, kAccessoryCount = 14, kCountryCount = 12;
inline constexpr int kPaintFlag = 8, kHornAnthem = 8;                       // The two that depend on the country
using LookCode = int64_t;                                                   // Everything the others need to know about a car
inline constexpr int kLookPaintShift = 19, kLookHornShift = 23, kLookKillFxShift = 27, kLookAccessoryShift = 31, kLookCountryShift = 35; // Four bits each
inline constexpr LookCode kLookMask = (LookCode{ 1 } << 39) - 1;
constexpr int LookPaint(LookCode look)     { return static_cast<int>((look >> kLookPaintShift) & 15); }
constexpr int LookHorn(LookCode look)      { return static_cast<int>((look >> kLookHornShift) & 15); }
constexpr int LookKillFx(LookCode look)    { return static_cast<int>((look >> kLookKillFxShift) & 15); }
constexpr int LookAccessory(LookCode look) { return static_cast<int>((look >> kLookAccessoryShift) & 15); }
constexpr int LookCountry(LookCode look)   { return static_cast<int>((look >> kLookCountryShift) & 15); }
constexpr int HornCode(LookCode look)      { return LookHorn(look) | (LookCountry(look) << 4); } // The anthem depends on the country
constexpr LookCode MakeLook(int style, bool spikes, int body, int paint, int horn, int killFx, int accessory, int country) {
    return static_cast<LookCode>((style & 0xFFFF) | (spikes ? kLookSpikes : 0) | ((body << kLookBodyShift) & kLookBodyMask)) | (static_cast<LookCode>(paint) << kLookPaintShift)
         | (static_cast<LookCode>(horn) << kLookHornShift) | (static_cast<LookCode>(killFx) << kLookKillFxShift) | (static_cast<LookCode>(accessory) << kLookAccessoryShift)
         | (static_cast<LookCode>(country) << kLookCountryShift);
}
// A look received from the network: whatever does not exist becomes the free one
constexpr LookCode CleanLook(LookCode l) {
    return MakeLook(static_cast<int>(l & 0xFFFF), (l & kLookSpikes) != 0, static_cast<int>((l & kLookBodyMask) >> kLookBodyShift), LookPaint(l) < kPaintCount ? LookPaint(l) : 0, LookHorn(l) < kHornCount ? LookHorn(l) : 0,
                    LookKillFx(l) < kKillFxCount ? LookKillFx(l) : 0, LookAccessory(l) < kAccessoryCount ? LookAccessory(l) : 0, LookCountry(l) < kCountryCount ? LookCountry(l) : 0);
}

// What the player chose in the Garage, one for each vehicle. Looks and sounds only: same hits and same HP
struct CarSetup {
    int  look      = 2077;  // Style number: paint and equipment (0..65535)
    int  body      = 0;     // Silhouette
    int  paint     = 0;     // Special paint
    int  horn      = 0;
    int  killFx    = 0;
    int  accessory = 0;
    int  country   = 0;     // For the flag and the anthem
    bool spikes    = true;  // Spiked bumper: impales the pedestrians
    LookCode Full() const { return MakeLook(look, spikes, body, paint, horn, killFx, accessory, country); }
    bool operator==(const CarSetup& o) const { return Full() == o.Full(); }
};

enum class VoiceMode : int { Off = 0, PushToTalk, Open };

struct Settings {
    SpeedUnit     speedUnit     = SpeedUnit::KMH;
    AIDifficulty  difficulty    = AIDifficulty::Normal;
    int           masterVolume  = 75;    // 0..100 (engine & SFX)
    int           musicVolume   = 40;    // 0..100 (independent from SFX)
    MusicMode     musicMode     = MusicMode::Auto;
    int           musicTrackIndex = 0;   // 0..kMusicTrackCount-1
    bool          muted         = false;
    VoiceMode     voiceMode     = VoiceMode::Off;           // Voice between players, online only (voice.h)
    int           voiceConsent  = 0;                        // 0: never asked, 1: agreed, 2: refused. No microphone without 1
    bool          voiceOnKill   = true;                     // Both microphones open for a moment after a kill between two players
    int           voiceVolume   = 100;                      // 0..100
    int           voiceSensitivity = 70;                    // 0..100, open microphone: what is loud enough to be sent
    bool          fullscreen    = false;
    CameraMode    cameraMode    = CameraMode::Chase;
    VisualQuality visualQuality = VisualQuality::Realistic; // Sky & reflections
    int           reflections   = 2;                        // See GraphicsPreset
    int           shadows       = 2;
    int           cityDetail    = 3;
    int           renderScale   = 100;                      // 50..100 %
    bool          steadyImage   = true;                     // Blends each frame with the previous ones: thin lines stop shimmering
    bool          lightMode     = false;                    // Performance level: one finishing pass, light furniture
    int           fpsTarget     = 0;                        // Aimed frame rate, held by lowering the definition of the 3D picture. 0: none, -1: the rate of the screen
    bool          celShading    = false;                    // 3-band shading + rim + halftone
    bool          inkOutlines   = false;                    // Ink outlines (exclusive with Cel-Shading)
    bool          postProcessing = true;                    // Bloom / ACES / grading / vignette
    AntiAliasing  antialiasing  = AntiAliasing::FXAA;
    bool          chaseRearviewMirror = false;              // Rear-view mirror in the chase views (always on in cockpit)
    bool          proximityRadar      = true;               // Blind-spot radar around the reticle
    float         kbSteerSensitivity  = 1.0f;
    float         gpSteerSensitivity  = 1.0f;
    float         gpStickDeadzone     = 0.16f;
    ControlBinding binds[kActionCount] = {};                // Filled by the constructor
    CarSetup      garage[kDmArchetypeCount] = {};           // One for each vehicle
    bool          showBlood           = true;
    bool          autoUpdate          = true;               // Looks for a newer release when the game starts
    char          playerName[16]  = "PILOTE";
    bool          showDriverNames = true;                   // Name plates above the cars
    bool          showFps         = false;
    bool          vsync           = true;
    int           fpsLimit        = 0;                      // 60 / 120 / 144 / 240 / 0 (unlimited). With vsync, a cap under the rate of the screen makes the image judder
    char          lastRoomCode[16] = "";
    char          lastLanIp[24]    = "127.0.0.1";
    // Match setup
    DmWinFormat   dmFormat           = DmWinFormat::TimeAndKills;
    int           dmTimeLimitSec     = 300;                 // 180 / 300 / 480 s
    int           dmKillLimit        = 15;                  // 10 / 15 / 25
    int           dmBotCount         = 10;                  // Total combatants: 6 / 8 / 10 / 12
    uint32_t      dmCitySeed         = 2083u;               // 1..99999, drawn again for every match (see NextCitySeed)
    DmAmbiance    dmAmbiance         = DmAmbiance::NeonRain;
    DmCity        dmCity             = DmCity::Neon;
    DmArchetype   dmVehicleArchetype = DmArchetype::ArmoredMuscle;
    bool          dmFunctionalDamage = true;
    uint32_t      dmMatchSeed        = 0;                   // Not saved: makes every solo match different

    Settings() { for (int i = 0; i < kActionCount; ++i) binds[i] = kActions[i].def; }
    const ControlBinding& Bind(GameAction a) const { return binds[static_cast<int>(a)]; }
    CarSetup&       Car()       { return garage[static_cast<int>(dmVehicleArchetype)]; } // Of the chosen vehicle
    const CarSetup& Car() const { return garage[static_cast<int>(dmVehicleArchetype)]; }
    LookCode        FullLook() const { return Car().Full(); } // What the others see
};

// Number of the city of the next match, always another one. roll: any random number
inline uint32_t NextCitySeed(uint32_t current, uint32_t roll) {
    const uint32_t next = roll % 99999u + 1u;
    return next == current ? next % 99999u + 1u : next;
}

// Multiplayer network tuning
struct NetParams {
    int      maxHumanPlayers = 8;
    float    sendRateHz      = 20.0f;  // Car state broadcast rate
    float    lobbySyncHz     = 2.0f;   // Lobby roster & settings refresh rate
    float    peerTimeoutSec  = 8.0f;   // Disconnect a peer silent for longer than this
    uint16_t lanDefaultPort  = 27055;
    float    quickChatDuration = 3.5f;
    float    quickChatCooldown = 0.6f;
    float    browserRefreshSec      = 4.0f;
    float    browserScanWindowSec   = 1.25f;
    float    browserEntryTimeoutSec = 9.0f;
};

// Global read-only tuning tables
inline const PhysicsParams        kPhysics{};
inline const WeatherParams        kWeather{};
inline const DayNightParams       kDayNight{};
inline const SkyCelestialParams   kSky{};
inline const CelShadingParams     kCel{};
inline const PostFxParams         kPost{};
inline const MusicParams          kMusic{};
inline const AudioParams          kAudio{};
inline const NetParams            kNet{};
inline const ControlParams        kControls{};
inline const ProximityRadarParams kRadar{};
inline const VisualDamageParams   kVisDmg{};
inline const DeathmatchParams     kDM{};
inline const GraphicsParams       kGfx{};

inline void ResetControlsToDefaults(Settings& s) {
    s.kbSteerSensitivity = 1.0f;
    s.gpSteerSensitivity = 1.0f;
    s.gpStickDeadzone    = 0.16f;
    for (int i = 0; i < kActionCount; ++i) s.binds[i] = kActions[i].def;
}

// Escape, F11, 1..4 (quick chat) and Print Screen keep their fixed role
inline bool IsBindable(int column, int code) {
    if (code == 0) return true;
    if (column == 2) return code > kPadCode && code <= kPadCode + GAMEPAD_BUTTON_RIGHT_THUMB && code != kPadCode + GAMEPAD_BUTTON_MIDDLE;
    if (code >= kMouseCode) return code <= kMouseCode + MOUSE_BUTTON_BACK;
    return code > 0 && code < 512 && code != KEY_ESCAPE && code != KEY_F11 && code != KEY_PRINT_SCREEN
        && !(code >= KEY_ONE && code <= KEY_FOUR) && !(code >= KEY_KP_1 && code <= KEY_KP_4);
}

// Gives a key to an action. When another one already used it, the two are exchanged: nothing is ever shared.
// Returns the other action, or -1
inline int AssignBinding(Settings& s, int action, int column, int code) {
    int& slot = s.binds[action].Slot(column);
    const int old = slot;
    if (code == old || !IsBindable(column, code)) return -1;
    int other = -1;
    if (code != 0) {
        for (int a = 0; a < kActionCount; ++a) {
            for (int c = (column == 2 ? 2 : 0); c < (column == 2 ? 3 : 2); ++c) {
                if (s.binds[a].Slot(c) != code) continue;
                s.binds[a].Slot(c) = (a == action) ? 0 : old;
                if (a != action) other = a;
            }
        }
    }
    slot = code;
    return other;
}

inline void ApplyGraphicsLevel(Settings& s, int level) {
    const GraphicsPreset& p = kGraphicsPresets[level < 0 ? 0 : (level >= kGraphicsLevelCount ? kGraphicsLevelCount - 1 : level)];
    s.visualQuality = p.visualQuality;
    s.reflections   = p.reflections;
    s.shadows       = p.shadows;
    s.cityDetail    = p.cityDetail;
    s.renderScale   = p.renderScale;
    s.lightMode     = p.lightMode;
}

inline GraphicsLevel GetGraphicsLevel(const Settings& s) {
    for (int i = 0; i < kGraphicsLevelCount; ++i) {
        const GraphicsPreset& p = kGraphicsPresets[i];
        if (s.visualQuality == p.visualQuality && s.reflections == p.reflections && s.shadows == p.shadows && s.cityDetail == p.cityDetail && s.renderScale == p.renderScale && s.lightMode == p.lightMode)
            return static_cast<GraphicsLevel>(i);
    }
    return GraphicsLevel::Custom;
}

inline const char* GraphicsLevelLabel(GraphicsLevel l) {
    return l == GraphicsLevel::Custom ? "PERSONNALISE" : kGraphicsPresets[static_cast<int>(l)].name;
}
inline float SpeedToDisplay(float metersPerSec, SpeedUnit unit) {
    if (unit == SpeedUnit::MPH) return metersPerSec * 2.236936f;
    return metersPerSec * 3.6f;
}

inline const char* SpeedUnitLabel(SpeedUnit unit) {
    return (unit == SpeedUnit::MPH) ? "MPH" : "KM/H";
}

inline const char* VisualQualityLabel(VisualQuality q) {
    return (q == VisualQuality::Realistic) ? "REALISTE" : "STANDARD";
}

inline const char* AntiAliasingLabel(AntiAliasing aa) {
    switch (aa) {
        case AntiAliasing::MSAA: return "MSAA";
        case AntiAliasing::FXAA: return "FXAA";
        default:                 return "OFF";
    }
}

inline constexpr int kFpsTargets[] = { 0, -1, 60, 120, 144, 165, 200, 240 };
inline constexpr int kFpsTargetCount = static_cast<int>(sizeof(kFpsTargets) / sizeof(kFpsTargets[0]));

inline std::string FpsTargetLabel(int fps) { return fps == 0 ? "AUCUN" : fps < 0 ? "CEUX DE L'ECRAN" : std::to_string(fps) + " FPS"; }

inline const char* FpsLimitLabel(int fps) {
    switch (fps) {
        case 60:  return "60 FPS";
        case 120: return "120 FPS";
        case 144: return "144 FPS";
        case 240: return "240 FPS";
        default:  return "ILLIMITE";
    }
}

inline const char* MusicModeLabel(MusicMode m) {
    switch (m) {
        case MusicMode::Shuffle: return "ALEATOIRE";
        case MusicMode::Loop:    return "BOUCLE";
        case MusicMode::Manual:  return "MANUEL 01..43";
        default:                 return "AUTO";
    }
}

inline const char* MusicCategoryLabel(MusicCategory c) {
    switch (c) {
        case MusicCategory::MenuLobby:       return "MENU";
        case MusicCategory::ArcadeFm:       return "ARCADE FM";
        case MusicCategory::NightUrban:      return "NUIT & URBAIN";
        case MusicCategory::Percussive:        return "ELECTRO PERCUSSIF";
        case MusicCategory::DarkSynth:     return "DARK SYNTH";
        case MusicCategory::DeathmatchCyber: return "COMBAT CYBERPUNK";
        default:                             return "OUTRUN";
    }
}

inline const char* DmWinFormatLabel(DmWinFormat f) {
    switch (f) {
        case DmWinFormat::TimeOnly:  return "TEMPS";
        case DmWinFormat::KillsOnly: return "KILLS";
        default:                     return "TEMPS + KILLS";
    }
}

inline const char* DmAmbianceLabel(DmAmbiance a) {
    switch (a) {
        case DmAmbiance::CyberNight: return "NUIT CYBERPUNK";
        case DmAmbiance::Dusk:       return "CREPUSCULE";
        case DmAmbiance::Sunny:      return "PLEIN SOLEIL";
        case DmAmbiance::Dynamic:    return "CYCLE DYNAMIQUE";
        default:                     return "PLUIE NEON";
    }
}

inline const char* DmArchetypeLabel(DmArchetype a) {
    int idx = static_cast<int>(a);
    if (idx < 0 || idx >= kDmArchetypeCount) idx = 1;
    return kDM.archetypes[idx].name;
}

inline const char* DmWeaponLabel(DmWeaponKind w) {
    switch (w) {
        case DmWeaponKind::Rockets:        return "ROQUETTES";
        case DmWeaponKind::HomingMissiles: return "MISSILES GUIDES";
        case DmWeaponKind::Mines:          return "MINES PROX.";
        case DmWeaponKind::Emp:            return "ONDE EMP";
        case DmWeaponKind::NitroRam:       return "BELIER NITRO";
        case DmWeaponKind::SuperOrbital:   return "MORTIER ORBITAL";
        case DmWeaponKind::Switch:         return "SWITCH";
        case DmWeaponKind::OrbitalStrike:  return "FRAPPE ORBITALE";
        case DmWeaponKind::HotPotato:      return "PATATE CHAUDE";
        case DmWeaponKind::BlackHole:      return "TROU NOIR";
        case DmWeaponKind::Ghost:          return "FANTOME";
        default:                           return "GATLING";
    }
}

inline const char* CameraModeLabel(CameraMode m) {
    switch (m) {
        case CameraMode::ChaseClose: return "POURSUITE PROCHE";
        case CameraMode::Cockpit:    return "COCKPIT / NEZ";
        default:                     return "POURSUITE";
    }
}

// Style rule: ink outlines are disabled while Cel-Shading is active
inline void EnforceStyleRules(Settings& s) {
    if (s.celShading) s.inkOutlines = false;
}

} // namespace game
