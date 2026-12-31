#pragma once

#include "config.h"
#include "deathmatch.h"
#include "music.h"
#include "raylib.h"
#include <atomic>
#include <thread>
#include <array>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace game {

// Volume, side and share of the muffled version for a sound placed in the city
struct SoundMix { float gain = 0.0f, dull = 0.0f, pan = 0.5f; };
SoundMix MixSound(Vector3 at, const SoundReach& reach, Vector3 ear, Vector3 earRight);

// 100% procedural audio synthesizer (continuous engine + tires + wind + one-shot SFX).
class AudioSystem {
public:
    void Init();
    void Shutdown();

    // driving: match on screen (engines, tires, combat sounds); otherwise menu music and rain only
    void UpdateDeathmatch(DeathmatchWorld& dm, const Camera3D& listenerCam, const Settings& settings,
                          const MusicContext& musicCtx, float frameDt, bool driving, bool isPaused = false, bool killVoice = false);

    int  NextMusicTrack(const MusicContext& musicCtx, MusicMode mode);
    void SelectMusicTrack(int trackIndex, bool immediate = false);
    int  GetCurrentMusicTrack() const { return musicEngine_.GetCurrentTrackIndex(); }

    void PlayMenuClick();
    void PlayMenuConfirm();
    void PlayHorn(int code, float gain = 1.0f); // HornCode(look)

private:
    bool        ready_       = false;
    std::atomic<bool> sfxReady_{ false }; // Sounds of the fight computed
    std::thread builder_;
    void BuildCombatSfx();
    AudioStream synthStream_{};

    // Synthesized one-shot sound effects
    Sound sfxMenuClick_{};
    Sound sfxMenuConfirm_{};

    // Deathmatch Cyberpunk procedural combat SFX (15 effects)
    static constexpr int kGatlingVariants = 6, kGatlingFar = 4;
    std::array<Sound, kGatlingVariants> sfxGatling_{};   // Local cannon: dry, metallic, with a street echo
    std::array<Sound, kGatlingFar>      sfxGatlingFar_{};
    std::array<Sound, 3> sfxCase_{};
    // Passers-by: six voices (men, women, children), each with its own cries
    static constexpr int kVoices = 6, kFearCries = 5, kPainCries = 3;
    std::array<Sound, kVoices * kFearCries> sfxFear_{};
    std::array<Sound, kVoices * kPainCries> sfxPain_{};
    std::array<int, 4> lastCries_{ { -1, -1, -1, -1 } }; // Never the same one twice in a row
    int                cryCount_ = 0;
    std::array<Sound, 2> sfxPedHit_{};
    Sound sfxNearMiss_{};
    Sound sfxNitro_{};
    Sound sfxBallDrop_{};
    Sound sfxBallHit_{};
    Sound sfxHorn_{};
    std::array<Sound, kHornCount + kCountryCount - 1> sfxCarHorn_{}; // Same order as the table of unlocks, then the other anthems
    Sound sfxWarnMine_{};    // A mine lies on the way
    Sound sfxDmBulletHit_{};
    Sound sfxDmRocket_{};
    Sound sfxDmLockOn_{};
    Sound sfxDmMissile_{};
    Sound sfxWarnLock_{};    // Somebody aims at the player
    Sound sfxWarnMissile_{}; // A missile is on its way
    Sound sfxDmFlares_{};
    Sound sfxDmMine_{};
    Sound sfxDmExplosion_{};
    Sound sfxDmChain_{};
    Sound sfxDmCollapse_{};
    Sound sfxDmTremble_{};
    Sound sfxDmEmp_{};
    Sound sfxDmNitroRam_{};
    Sound sfxDmBlackout_{};
    Sound sfxDmOrbital_{};
    Sound sfxDmPickup_{};
    Sound sfxDmKill_{};

    // Continuous DSP oscillator state
    double enginePhase1_ = 0.0;
    double enginePhase2_ = 0.0;
    double enginePhase3_ = 0.0;
    double enginePhase4_ = 0.0;
    float  engineLp1_    = 0.0f;
    float  engineLp2_    = 0.0f;
    float  screechLp1_   = 0.0f;
    float  screechBp1_   = 0.0f;
    float  screechLp2_   = 0.0f;
    float  screechBp2_   = 0.0f;
    float  windLpL_      = 0.0f;
    float  windLpR_      = 0.0f;
    // Pink-noise rainfall & wet-road rolling hiss filters
    float  pinkB0L_      = 0.0f;
    float  pinkB1L_      = 0.0f;
    float  pinkB2L_      = 0.0f;
    float  pinkB0R_      = 0.0f;
    float  pinkB1R_      = 0.0f;
    float  pinkB2R_      = 0.0f;
    float  rainLpL_      = 0.0f;
    float  rainLpR_      = 0.0f;
    float  wetHiL_       = 0.0f;
    float  wetLoL_       = 0.0f;
    float  wetHiR_       = 0.0f;
    float  wetLoR_       = 0.0f;
    float  shiftCutEnv_  = 0.0f;
    int    shotCount_    = 0;
    float  spinHold_     = 0.0f;   // The barrels are driven while this lasts
    float  spin_         = 0.0f;   // 0..1, slow to stop
    double spinPhase_    = 0.0;
    float  nitroGain_    = 0.0f, nitroTarget_ = 0.0f, nitroLp_ = 0.0f;
    float  screamWait_   = 0.0f;
    float  warnWait_     = 0.0f;
    float  mineWait_     = 0.0f;
    bool   wasChased_    = false;
    uint32_t noiseState_ = 0x98765432u;

    // Smoothed player & weather parameters
    float  smoothRevs_   = 0.1f;   // 0..1
    float  smoothDrift_  = 0.0f;
    float  smoothSpeed_  = 0.0f;
    float  smoothThrot_  = 0.0f;
    float  smoothGround_ = 1.0f;
    float  smoothRain_   = 0.0f;
    float  smoothWet_    = 0.0f;
    int    playerGear_   = 0;

    // Nearby opponent stereo Doppler voices
    static constexpr int kMaxAiVoices = 4;
    struct AiEngineVoice {
        int    carId      = -1;
        double phase1     = 0.0;
        double phase2     = 0.0;
        float  lp         = 0.0f;
        float  targetFreq = 90.0f;
        float  smoothFreq = 90.0f;
        float  targetGain = 0.0f;
        float  smoothGain = 0.0f;
        float       targetPan  = 0.0f;
        float       smoothPan  = 0.0f;
        DmArchetype archetype  = DmArchetype::ArmoredMuscle;
    };
    std::array<AiEngineVoice, kMaxAiVoices> aiVoices_{};

    MusicEngine musicEngine_{};
    float       lastSfxGain_ = 0.75f;
    float       duck_        = 0.0f; // 1 while the voice of a kill is heard

    // Sounds that come from somewhere: several can overlap, each with its own volume and side, and the far ones are muffled
    static constexpr int kCopies = 5;
    struct PlacedSfx {
        const Sound* of = nullptr;
        Sound        dull{};         // Same sound through several streets
        bool         ownDull = true;
        struct Copy { Sound dry{}, dull{}; float gain = 0.0f; };
        std::array<Copy, kCopies> copies{};
    };
    std::vector<PlacedSfx> placed_;
    std::vector<std::pair<const void*, std::vector<int16_t>>> waves_; // Kept until the muffled versions are made
    Vector3 earPos_{ 0, 0, 0 }, earRight_{ 1, 0, 0 };
    Sound Keep(const Wave& w);
    void  Place(const Sound& snd, const Sound* dull = nullptr);
    void  BuildPlaced();
    void  PlayAt(const Sound& snd, Vector3 at, const SoundReach& reach, float volume = 1.0f, float pitch = 1.0f);
    void  PlayAll(const DmSoundAt& where, const SoundReach& reach, const Sound& snd, float volume = 1.0f, float pitch = 1.0f);

    Sound BuildToneSfx(float freqStart, float freqEnd, float duration, float amp, bool chord = false, bool noise = false);
    Sound BuildArpeggioSfx(const float* freqs, int count, float stepDur, float amp);
    Sound BuildFilteredNoiseSfx(float duration, float cutoffStart, float cutoffEnd, float amp, bool rumble);
    Sound BuildSfx(float seconds, const std::function<float(float t, float noise)>& wave, float loudness = 0.0f); // loudness: same average level for all
    void  ForEachCitySfx(const std::function<void(Sound&)>& f);
    void  BuildCitySfx();
    void  BuildCarHorns();
    void  BuildVoices();
    void  PlayCry(const DmAudioEvents& ev, const Camera3D& ear);
    void  PlaySfx(Sound& snd, float volume = 1.0f, float pitch = 1.0f);
    void  UpdateNearbyVoices(const DeathmatchWorld& dm, const Camera3D& listenerCam, bool enginesOn);
    void  FillSynthBuffer(int16_t* dst, int frames, float sfxGain, float musicGain,
                          bool enginesOn, DmArchetype archetype);
};

} // namespace game
