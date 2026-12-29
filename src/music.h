#pragma once

#include "config.h"
#include <cstdint>

namespace game {

enum class MusicScale : int {
    Major = 0,
    Minor,
    Dorian,
    Phrygian
};

enum class BassTimbre : int {
    SawFilter = 0,
    FmSlap,
    Sub808,
    AcidSquare
};

enum class ChordTimbre : int {
    WarmPad = 0,
    FmStab,
    PluckArp,
    DarkPad
};

enum class LeadTimbre : int {
    FmBrass = 0,
    RetroPulse,
    DetunedSuper,
    FmBell,
    PhonkCowbell
};

struct MusicTrackInfo {
    int           id;             // 0..42
    const char*   title;          // Short ASCII / French title
    MusicCategory category;
    float         bpm;
    int           rootMidi;       // e.g. 48 = C3
    MusicScale    scale;
    int           totalBars;      // Total bars per seamless loop
    int           verseChords[4]; // Scale degrees (0..6) for Verse/Intro
    int           chorusChords[4];// Scale degrees (0..6) for Chorus/Final
    BassTimbre    bassTimbre;
    ChordTimbre   chordTimbre;
    LeadTimbre    leadTimbre;
    uint8_t       drumPattern;    // 0..7
    uint8_t       bassPattern;    // 0..7
    uint8_t       arpPattern;     // 0..7
    uint8_t       melodyPattern;  // 0..11
    uint32_t      seed;           // Deterministic variation seed
};

const MusicTrackInfo& GetMusicTrackInfo(int trackIndex);
int GetMusicCategoryFirstTrack(MusicCategory cat);
int GetMusicCategoryTrackCount(MusicCategory cat);

// Context passed from game state to select appropriate track in Auto mode
struct MusicContext {
    AppState appState = AppState::Menu;
    bool     dmHighIntensity = false; // Streak, most wanted, overtime, last seconds
};

// 100% procedural, zero-allocation real-time music synthesizer with 43 original tracks,
// and dual-deck equal-power crossfade.
class MusicEngine {
public:
    MusicEngine();

    void Reset();

    // Update mode/context from main thread (may trigger smooth crossfade)
    void UpdateContext(const MusicContext& ctx, const Settings& settings, float dt);

    // Immediately switch to a specific track (0..42) with smooth crossfade
    void SelectTrack(int trackIndex, bool immediate = false);

    // Skip to next track according to current MusicMode; returns new track index (0..42)
    int NextTrack(const MusicContext& ctx, MusicMode mode);

    // Render stereo float samples strictly bounded in [-1, 1] (zero heap allocations!)
    void RenderStereo(float* outL, float* outR, int frames, int sampleRate, float volumeScale);

    int   GetCurrentTrackIndex() const { return currentTrack_; }
    bool  IsCrossfading() const { return crossfading_; }
    void  SetIntensityBoost(float boost01) { intensityBoost_ = boost01 < 0.0f ? 0.0f : (boost01 > 1.0f ? 1.0f : boost01); }
    float GetIntensityBoost() const { return intensityBoost_; }

private:
    enum class SongSection : int {
        Intro = 0,
        Verse,
        PreChorus,
        Chorus,
        Break,
        ChorusFinal
    };

    struct DeckState {
        int      trackIdx    = 0;
        bool     active      = false;
        double   stepAccum   = 0.0;   // Samples accumulated in current 16th-note step
        int      stepInBar   = 0;     // 0..15
        int      barIndex    = 0;     // 0..totalBars-1
        uint32_t rng         = 0x12345678u;

        // Bass voice
        double bassPhase     = 0.0;
        double bassModPhase  = 0.0;
        float  bassFreq      = 55.0f;
        float  bassTargetHz  = 55.0f;
        float  bassEnv       = 0.0f;
        float  bassModEnv    = 0.0f;
        float  bassGate      = 0.0f;
        float  bassLp1       = 0.0f;
        float  bassLp2       = 0.0f;

        // 3-voice polyphonic chord pad / stab
        double padPhase[3]   = { 0.0, 0.0, 0.0 };
        double padPhase2[3]  = { 0.0, 0.0, 0.0 };
        float  padFreq[3]    = { 220.0f, 261.6f, 329.6f };
        double padDtA[3]     = { 0.0, 0.0, 0.0 };
        double padDtB[3]     = { 0.0, 0.0, 0.0 };
        float  padEnv        = 0.0f;
        float  padGate       = 0.0f;
        float  padLpL        = 0.0f;
        float  padLpR        = 0.0f;

        // Arpeggiator voice
        double arpPhase      = 0.0;
        float  arpFreq       = 440.0f;
        double arpDt         = 0.0;
        float  arpEnv        = 0.0f;
        float  arpPan        = 0.0f;
        float  arpLp         = 0.0f;

        // Lead melodic voice
        double leadPhase1    = 0.0;
        double leadPhase2    = 0.0;
        double leadModPhase  = 0.0;
        double vibratoPhase  = 0.0;
        float  leadFreq      = 440.0f;
        float  leadEnv       = 0.0f;
        float  leadModEnv    = 0.0f;
        float  leadGate      = 0.0f;
        float  leadLp        = 0.0f;

        // Procedural analog drums
        double kickPhase     = 0.0;
        float  kickEnv       = 0.0f;
        float  kickPitchEnv  = 0.0f;
        double snarePhase    = 0.0;
        float  snareEnv      = 0.0f;
        float  snareToneEnv  = 0.0f;
        float  snareBp       = 0.0f;
        float  snareLp       = 0.0f;
        float  clapEnv       = 0.0f;
        float  clapTimer     = 0.0f;
        float  clapLp        = 0.0f;
        float  hatEnv        = 0.0f;
        float  hatDecay      = 0.996f;
        float  hatHp         = 0.0f;
        float  hatPrevN      = 0.0f;
        float  crashEnv      = 0.0f;
        float  crashHp       = 0.0f;
        float  crashPrevN    = 0.0f;

        // Deck output filters (mid-scoop & DC block)
        float  midLp1L       = 0.0f;
        float  midLp2L       = 0.0f;
        float  midLp1R       = 0.0f;
        float  midLp2R       = 0.0f;
        float  dcInL         = 0.0f;
        float  dcOutL        = 0.0f;
        float  dcInR         = 0.0f;
        float  dcOutR        = 0.0f;
        int    cachedRate    = 44100;
    };

    DeckState decks_[2]{};
    int       activeDeck_     = 0;
    int       currentTrack_   = 0;
    bool      crossfading_    = false;
    float     crossfadePos_   = 0.0f; // 0..1
    float     crossfadeDur_   = 2.0f;

    float     intensityBoost_ = 0.0f;

    // Context tracking for Auto mode
    MusicCategory lastAutoCat_   = MusicCategory::MenuLobby;
    bool          hasAutoCat_    = false;
    uint32_t      shuffleRng_    = 0xA9E5C0DEu;
    bool          loopCompleted_ = false;

    static SongSection GetSectionForBar(int bar, int totalBars);
    static int         ScaleNoteMidi(int rootMidi, MusicScale scale, int degree, int octaveOffset);
    static float       MidiToHz(float midi);
    static MusicCategory ResolveAutoCategory(const MusicContext& ctx);
    int                PickTrackForAuto(MusicCategory cat);
    int                PickShuffleTrack(int excludeTrack);

    void InitDeck(DeckState& d, int trackIndex);
    void TriggerStep(DeckState& d, int sampleRate);
    void RenderDeckSample(DeckState& d, int sampleRate, float& outL, float& outR);
    void SanitizeDeck(DeckState& d);
};

} // namespace game
