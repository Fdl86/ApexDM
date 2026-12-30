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

namespace game {

// 100% procedural audio synthesizer (continuous engine + tires + wind + one-shot SFX).
class AudioSystem {
public:
    void Init();
    void Shutdown();

    // driving: match on screen (engines, tires, combat sounds); otherwise menu music and rain only
    void UpdateDeathmatch(DeathmatchWorld& dm, const Camera3D& listenerCam, const Settings& settings,
                          const MusicContext& musicCtx, float frameDt, bool driving, bool isPaused = false);

    int  NextMusicTrack(const MusicContext& musicCtx, MusicMode mode);
    void SelectMusicTrack(int trackIndex, bool immediate = false);
    int  GetCurrentMusicTrack() const { return musicEngine_.GetCurrentTrackIndex(); }

    void PlayMenuClick();
    void PlayMenuConfirm();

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

    Sound BuildToneSfx(float freqStart, float freqEnd, float duration, float amp, bool chord = false, bool noise = false);
    Sound BuildArpeggioSfx(const float* freqs, int count, float stepDur, float amp);
    Sound BuildFilteredNoiseSfx(float duration, float cutoffStart, float cutoffEnd, float amp, bool rumble);
    Sound BuildSfx(float seconds, const std::function<float(float t, float noise)>& wave, float loudness = 0.0f); // loudness: same average level for all
    void  ForEachCitySfx(const std::function<void(Sound&)>& f);
    void  BuildCitySfx();
    void  BuildVoices();
    void  PlayCry(const DmAudioEvents& ev, const Camera3D& ear);
    void  PlaySfx(Sound& snd, float volume = 1.0f, float pitch = 1.0f);
    void  UpdateNearbyVoices(const DeathmatchWorld& dm, const Camera3D& listenerCam, bool enginesOn);
    void  FillSynthBuffer(int16_t* dst, int frames, float sfxGain, float musicGain,
                          bool enginesOn, DmArchetype archetype);
};

} // namespace game
