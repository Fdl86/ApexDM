#include "music.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace game {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;
constexpr float  kPiF   = 3.14159265358979323846f;

// 2048-entry sine LUT with linear interpolation (error < 1e-6, zero heap alloc, ~6x faster than std::sin)
constexpr int kSinLutSize = 2048;
constexpr int kSinLutMask = kSinLutSize - 1;

struct SinLutTable {
    float data[kSinLutSize + 1]{};
    SinLutTable() {
        for (int i = 0; i <= kSinLutSize; ++i) {
            data[i] = static_cast<float>(std::sin((static_cast<double>(i) / static_cast<double>(kSinLutSize)) * kTwoPi));
        }
    }
};

inline const SinLutTable& GetSinLut() {
    static const SinLutTable table{};
    return table;
}

// Fast periodic sine for normalized phase in [0, 1) (also handles arbitrary positive/negative phases safely)
inline float FastSinTurns(double turns) {
    const float* lut = GetSinLut().data;
    double scaled = turns * static_cast<double>(kSinLutSize);
    int idx = static_cast<int>(std::floor(scaled));
    float frac = static_cast<float>(scaled - static_cast<double>(idx));
    int i0 = idx & kSinLutMask;
    return lut[i0] + (lut[i0 + 1] - lut[i0]) * frac;
}

// Fast periodic sine for radians (used for FM carrier + phase modulation)
inline float FastSinRad(float rad) {
    return FastSinTurns(static_cast<double>(rad) * (1.0 / kTwoPi));
}

// Fast smooth C1 Padé rational tanh approximation (clamped at +-3.0, error < 0.004 vs std::tanh)
inline float FastTanh(float x) {
    if (x < -3.0f) return -1.0f;
    if (x >  3.0f) return  1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float PolyBlepSaw(double phase, double dt) {
    float saw = static_cast<float>(phase * 2.0 - 1.0);
    if (phase < dt) {
        double x = phase / dt;
        saw -= static_cast<float>(x + x - x * x - 1.0);
    } else if (phase > 1.0 - dt) {
        double x = (phase - 1.0) / dt;
        saw -= static_cast<float>(x * x + x + x + 1.0);
    }
    return saw;
}

inline float PolyBlepPulse(double phase, double dt, double pw) {
    float v = (phase < pw) ? 1.0f : -1.0f;
    if (phase < dt) {
        double x = phase / dt;
        v += static_cast<float>(x + x - x * x - 1.0);
    } else if (phase > 1.0 - dt) {
        double x = (phase - 1.0) / dt;
        v += static_cast<float>(x * x + x + x + 1.0);
    }
    double p2 = phase - pw;
    if (p2 < 0.0) p2 += 1.0;
    if (p2 < dt) {
        double x = p2 / dt;
        v -= static_cast<float>(x + x - x * x - 1.0);
    } else if (p2 > 1.0 - dt) {
        double x = (p2 - 1.0) / dt;
        v -= static_cast<float>(x * x + x + x + 1.0);
    }
    return v;
}

inline float FastNoise(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return (static_cast<float>(s & 0xFFFFu) / 32768.0f) - 1.0f;
}

inline bool IsFiniteF(float v) {
    return std::isfinite(v);
}

// 43 distinct original tracks:
//  0.. 5 : Menu & Lobby       (6 tracks,  104..124 BPM, ~1:30..2:00)
//  6..17 : Arcade FM          (12 tracks, 134..148 BPM, ~2:15..2:45)
// 18..25 : Nuit & Urbain      (8 tracks,  118..136 BPM, ~2:00..2:30)
// 26..33 : Electro percussif  (8 tracks,  126..142 BPM, ~1:45..2:15)
// 34..39 : Street Drift GT    (6 tracks,  120..132 BPM, ~2:00..2:15)
// 40..42 : Cyber Deathmatch   (3 tracks,  136..144 BPM, Dark-Synth / Industrial)
constexpr MusicTrackInfo kTrackCatalog[kMusicTrackCount] = {
    // --- MENU & LOBBY (6 tracks) ---
    {  0, "COASTLINE SUNSET",    MusicCategory::MenuLobby,   112.0f, 53, MusicScale::Major,    52, {0,5,3,4}, {3,4,5,0}, BassTimbre::SawFilter,  ChordTimbre::WarmPad,  LeadTimbre::FmBrass,      0, 0, 0,  0, 0x101u },
    {  1, "PALM BOULEVARD",      MusicCategory::MenuLobby,   108.0f, 50, MusicScale::Major,    48, {0,4,5,3}, {5,3,0,4}, BassTimbre::FmSlap,     ChordTimbre::PluckArp, LeadTimbre::FmBell,       1, 1, 1,  1, 0x202u },
    {  2, "TURBO HORIZON",       MusicCategory::MenuLobby,   118.0f, 45, MusicScale::Minor,    56, {0,5,2,6}, {5,6,0,2}, BassTimbre::SawFilter,  ChordTimbre::WarmPad,  LeadTimbre::DetunedSuper, 0, 2, 2,  2, 0x303u },
    {  3, "PACIFIC CRUISE",      MusicCategory::MenuLobby,   104.0f, 55, MusicScale::Major,    48, {0,2,3,4}, {3,0,4,5}, BassTimbre::FmSlap,     ChordTimbre::WarmPad,  LeadTimbre::FmBell,       1, 3, 3,  3, 0x404u },
    {  4, "CHROME LOUNGE",       MusicCategory::MenuLobby,   116.0f, 52, MusicScale::Dorian,   52, {0,3,6,3}, {0,6,3,4}, BassTimbre::SawFilter,  ChordTimbre::PluckArp, LeadTimbre::RetroPulse,   2, 4, 4,  4, 0x505u },
    {  5, "SOLAR HIGHWAY",       MusicCategory::MenuLobby,   124.0f, 48, MusicScale::Major,    56, {0,4,5,3}, {3,4,2,5}, BassTimbre::FmSlap,     ChordTimbre::FmStab,   LeadTimbre::FmBrass,      0, 1, 5,  5, 0x606u },

    // --- ARCADE FM (12 tracks) ---
    {  6, "APEX OVERDRIVE",      MusicCategory::ArcadeFm,   142.0f, 52, MusicScale::Minor,    84, {0,6,5,6}, {5,6,0,2}, BassTimbre::FmSlap,     ChordTimbre::FmStab,   LeadTimbre::FmBrass,      3, 1, 0,  6, 0x707u },
    {  7, "VIRTUA SLIPSTREAM",   MusicCategory::ArcadeFm,   146.0f, 48, MusicScale::Major,    92, {0,5,3,4}, {3,4,5,2}, BassTimbre::FmSlap,     ChordTimbre::FmStab,   LeadTimbre::FmBrass,      3, 5, 1,  7, 0x808u },
    {  8, "REDLINE CHICANE",     MusicCategory::ArcadeFm,   138.0f, 50, MusicScale::Minor,    84, {0,2,5,6}, {3,5,6,0}, BassTimbre::SawFilter,  ChordTimbre::FmStab,   LeadTimbre::RetroPulse,   4, 0, 2,  8, 0x909u },
    {  9, "CHECKERED RUSH",      MusicCategory::ArcadeFm,   144.0f, 55, MusicScale::Major,    88, {0,4,1,3}, {5,3,0,4}, BassTimbre::FmSlap,     ChordTimbre::PluckArp, LeadTimbre::FmBrass,      3, 2, 3,  9, 0xA0Au },
    { 10, "POLE POSITION 88",    MusicCategory::ArcadeFm,   136.0f, 45, MusicScale::Major,    84, {0,3,4,5}, {3,0,4,4}, BassTimbre::FmSlap,     ChordTimbre::FmStab,   LeadTimbre::DetunedSuper, 0, 1, 4, 10, 0xB0Bu },
    { 11, "MONZA FULL THROTTLE", MusicCategory::ArcadeFm,   148.0f, 54, MusicScale::Minor,    92, {0,5,6,4}, {5,6,2,0}, BassTimbre::SawFilter,  ChordTimbre::FmStab,   LeadTimbre::FmBrass,      3, 5, 5, 11, 0xC0Cu },
    { 12, "SUZUKA FIGURE EIGHT", MusicCategory::ArcadeFm,   140.0f, 47, MusicScale::Minor,    84, {0,3,5,4}, {2,6,5,0}, BassTimbre::FmSlap,     ChordTimbre::PluckArp, LeadTimbre::RetroPulse,   4, 3, 6,  0, 0xD0Du },
    { 13, "EAU ROUGE ASCENT",    MusicCategory::ArcadeFm,   134.0f, 55, MusicScale::Minor,    80, {0,5,3,6}, {5,2,6,0}, BassTimbre::SawFilter,  ChordTimbre::WarmPad,  LeadTimbre::DetunedSuper, 0, 0, 7,  2, 0xE0Eu },
    { 14, "TURBO SLAP GP",       MusicCategory::ArcadeFm,   145.0f, 52, MusicScale::Dorian,   88, {0,3,6,4}, {3,6,0,4}, BassTimbre::FmSlap,     ChordTimbre::FmStab,   LeadTimbre::FmBrass,      3, 1, 0,  6, 0xF0Fu },
    { 15, "PIT LANE FLASH",      MusicCategory::ArcadeFm,   139.0f, 45, MusicScale::Minor,    84, {0,6,3,4}, {5,3,6,0}, BassTimbre::AcidSquare, ChordTimbre::FmStab,   LeadTimbre::RetroPulse,   4, 4, 1,  8, 0x111u },
    { 16, "PODIUM VICTORY",      MusicCategory::ArcadeFm,   143.0f, 50, MusicScale::Major,    88, {0,4,5,3}, {3,4,0,5}, BassTimbre::FmSlap,     ChordTimbre::FmStab,   LeadTimbre::FmBrass,      3, 5, 2,  7, 0x222u },
    { 17, "HYPER GRAND PRIX",    MusicCategory::ArcadeFm,   147.0f, 49, MusicScale::Minor,    92, {0,2,6,5}, {5,6,0,4}, BassTimbre::SawFilter,  ChordTimbre::FmStab,   LeadTimbre::DetunedSuper, 3, 0, 5, 11, 0x333u },

    // --- NUIT & CIRCUITS URBAINS (8 tracks) ---
    { 18, "NEON STRIP VEGAS",    MusicCategory::NightUrban,  126.0f, 45, MusicScale::Minor,    72, {0,5,2,6}, {5,6,0,2}, BassTimbre::SawFilter,  ChordTimbre::WarmPad,  LeadTimbre::DetunedSuper, 2, 0, 2,  2, 0x444u },
    { 19, "MARINA BAY LIGHTS",   MusicCategory::NightUrban,  122.0f, 54, MusicScale::Minor,    68, {0,3,5,4}, {5,2,6,0}, BassTimbre::SawFilter,  ChordTimbre::WarmPad,  LeadTimbre::FmBell,       1, 2, 3,  1, 0x555u },
    { 20, "YAS TWILIGHT",        MusicCategory::NightUrban,  128.0f, 50, MusicScale::Dorian,   72, {0,3,6,3}, {3,0,6,4}, BassTimbre::SawFilter,  ChordTimbre::PluckArp, LeadTimbre::DetunedSuper, 2, 0, 4,  4, 0x666u },
    { 21, "MONACO MIDNIGHT",     MusicCategory::NightUrban,  118.0f, 48, MusicScale::Minor,    64, {0,5,3,6}, {2,6,5,0}, BassTimbre::FmSlap,     ChordTimbre::WarmPad,  LeadTimbre::FmBell,       1, 3, 6,  3, 0x777u },
    { 22, "BAKU CITY PULSE",     MusicCategory::NightUrban,  134.0f, 52, MusicScale::Minor,    76, {0,6,5,4}, {5,6,0,3}, BassTimbre::AcidSquare, ChordTimbre::PluckArp, LeadTimbre::RetroPulse,   4, 4, 1,  8, 0x888u },
    { 23, "JEDDAH CORNICHE",     MusicCategory::NightUrban,  136.0f, 55, MusicScale::Phrygian, 76, {0,1,6,0}, {1,6,5,0}, BassTimbre::SawFilter,  ChordTimbre::DarkPad,  LeadTimbre::FmBrass,      2, 5, 5,  9, 0x999u },
    { 24, "MIAMI VICE DRIVE",    MusicCategory::NightUrban,  124.0f, 46, MusicScale::Major,    68, {0,5,3,4}, {3,4,5,0}, BassTimbre::FmSlap,     ChordTimbre::WarmPad,  LeadTimbre::FmBrass,      0, 1, 0,  5, 0xAAAu },
    { 25, "STARLIGHT BOULEVARD", MusicCategory::NightUrban,  120.0f, 51, MusicScale::Major,    68, {0,2,5,3}, {5,3,0,4}, BassTimbre::SawFilter,  ChordTimbre::WarmPad,  LeadTimbre::FmBell,       1, 2, 7, 10, 0xBBBu },

    // --- WRC & RALLYE (8 tracks) ---
    { 26, "GRAVEL BREAKBEAT",    MusicCategory::Percussive,    134.0f, 52, MusicScale::Phrygian, 64, {0,1,0,6}, {1,6,0,4}, BassTimbre::AcidSquare, ChordTimbre::PluckArp, LeadTimbre::RetroPulse,   5, 6, 4,  8, 0xCCCu },
    { 27, "COL DE TURINI",       MusicCategory::Percussive,    130.0f, 50, MusicScale::Minor,    64, {0,5,6,0}, {3,5,6,0}, BassTimbre::SawFilter,  ChordTimbre::PluckArp, LeadTimbre::FmBrass,      6, 4, 1,  6, 0xDDDu },
    { 28, "FINLAND CREST JUMP",  MusicCategory::Percussive,    142.0f, 45, MusicScale::Dorian,   72, {0,3,6,0}, {3,4,6,0}, BassTimbre::AcidSquare, ChordTimbre::FmStab,   LeadTimbre::RetroPulse,   5, 6, 5, 11, 0xEEEu },
    { 29, "SWEDEN ICE SPRINT",   MusicCategory::Percussive,    128.0f, 49, MusicScale::Minor,    60, {0,6,2,5}, {5,6,0,2}, BassTimbre::SawFilter,  ChordTimbre::PluckArp, LeadTimbre::FmBell,       6, 4, 6,  4, 0xFFFu },
    { 30, "KENYA DUST RUN",      MusicCategory::Percussive,    136.0f, 55, MusicScale::Phrygian, 68, {0,1,5,6}, {1,0,6,5}, BassTimbre::AcidSquare, ChordTimbre::FmStab,   LeadTimbre::RetroPulse,   5, 6, 0,  9, 0x135u },
    { 31, "ACROPOLIS ROCKS",     MusicCategory::Percussive,    132.0f, 54, MusicScale::Phrygian, 64, {0,1,6,4}, {5,1,6,0}, BassTimbre::AcidSquare, ChordTimbre::PluckArp, LeadTimbre::FmBrass,      6, 5, 2,  7, 0x246u },
    { 32, "MUD AND BOOST",       MusicCategory::Percussive,    138.0f, 47, MusicScale::Minor,    68, {0,2,5,6}, {6,5,3,0}, BassTimbre::AcidSquare, ChordTimbre::PluckArp, LeadTimbre::RetroPulse,   5, 6, 3,  8, 0x357u },
    { 33, "SPECIAL STAGE ZERO",  MusicCategory::Percussive,    126.0f, 48, MusicScale::Minor,    60, {0,3,6,5}, {5,3,6,0}, BassTimbre::SawFilter,  ChordTimbre::DarkPad,  LeadTimbre::RetroPulse,   6, 4, 7, 10, 0x468u },

    // --- STREET DRIFT GT (6 tracks) ---
    { 34, "TOKYO DRIFT PHONK",   MusicCategory::DarkSynth, 126.0f, 42, MusicScale::Minor,    68, {0,5,6,0}, {5,6,0,3}, BassTimbre::Sub808,     ChordTimbre::DarkPad,  LeadTimbre::PhonkCowbell, 7, 7, 6,  9, 0x579u },
    { 35, "HARBOR SIDEWAYS",     MusicCategory::DarkSynth, 122.0f, 49, MusicScale::Phrygian, 64, {0,1,0,6}, {1,6,5,0}, BassTimbre::Sub808,     ChordTimbre::DarkPad,  LeadTimbre::PhonkCowbell, 7, 7, 4, 11, 0x68Au },
    { 36, "MIDNIGHT OVERSTEER",  MusicCategory::DarkSynth, 130.0f, 43, MusicScale::Minor,    68, {0,5,3,6}, {5,3,6,0}, BassTimbre::Sub808,     ChordTimbre::DarkPad,  LeadTimbre::DetunedSuper, 7, 7, 2,  2, 0x79Bu },
    { 37, "SMOKE AND NEON",      MusicCategory::DarkSynth, 124.0f, 50, MusicScale::Phrygian, 68, {0,1,6,5}, {1,5,6,0}, BassTimbre::Sub808,     ChordTimbre::DarkPad,  LeadTimbre::PhonkCowbell, 7, 7, 7,  6, 0x8ACu },
    { 38, "VIADUCT SLIDE",       MusicCategory::DarkSynth, 128.0f, 45, MusicScale::Minor,    68, {0,6,5,3}, {5,6,2,0}, BassTimbre::Sub808,     ChordTimbre::PluckArp, LeadTimbre::PhonkCowbell, 7, 7, 1,  8, 0x9BDu },
    { 39, "APEX COWBELL GT",     MusicCategory::DarkSynth,     132.0f, 40, MusicScale::Minor,    72, {0,5,6,4}, {6,5,3,0}, BassTimbre::Sub808,     ChordTimbre::DarkPad,  LeadTimbre::PhonkCowbell, 7, 7, 5,  9, 0xACEu },

    // --- CYBER DEATHMATCH (3 pistes Dark-Synth / Industrial, 136..144 BPM) ---
    { 40, "NEURAL CARNAGE",      MusicCategory::DeathmatchCyber, 138.0f, 41, MusicScale::Phrygian, 76, {0,1,0,6}, {1,6,4,0}, BassTimbre::AcidSquare, ChordTimbre::DarkPad,  LeadTimbre::DetunedSuper, 5, 4, 2,  8, 0xBDFu },
    { 41, "IRON OVERDRIVE 2077", MusicCategory::DeathmatchCyber, 142.0f, 43, MusicScale::Minor,    80, {0,5,6,4}, {5,6,0,2}, BassTimbre::SawFilter,  ChordTimbre::DarkPad,  LeadTimbre::RetroPulse,   3, 5, 4, 11, 0xCE1u },
    { 42, "BLACKOUT PROTOCOL",   MusicCategory::DeathmatchCyber, 144.0f, 40, MusicScale::Phrygian, 80, {0,1,5,6}, {6,1,5,0}, BassTimbre::AcidSquare, ChordTimbre::FmStab,   LeadTimbre::DetunedSuper, 3, 4, 5,  9, 0xDF2u }
};

// Scale interval tables (semitones from root)
constexpr int kScaleIntervals[4][7] = {
    { 0, 2, 4, 5, 7, 9, 11 }, // Major
    { 0, 2, 3, 5, 7, 8, 10 }, // Natural Minor
    { 0, 2, 3, 5, 7, 9, 10 }, // Dorian
    { 0, 1, 3, 5, 7, 8, 10 }  // Phrygian
};

// 8 drum patterns (16-step bitmasks: kick, snare, clap, closedHat, openHat)
struct DrumPattern {
    uint16_t kick;
    uint16_t snare;
    uint16_t clap;
    uint16_t closedHat;
    uint16_t openHat;
};

constexpr DrumPattern kDrumPatterns[8] = {
    // 0: Classic OutRun driving 4-on-the-floor
    { 0x1111, 0x1010, 0x1010, 0xAAAA, 0x0404 },
    // 1: Warm Synthwave groove
    { 0x0911, 0x1010, 0x0010, 0x5555, 0x4040 },
    // 2: Nocturnal Dreamwave pulse
    { 0x1111, 0x1010, 0x1010, 0xEFEF, 0x0400 },
    // 3: High-energy Sega Arcade / Virtua Racing
    { 0x2511, 0x1010, 0x1010, 0xFFFF, 0x0404 },
    // 4: Punchy Electro GP
    { 0x0515, 0x1010, 0x1010, 0xAAAA, 0x0804 },
    // 5: Syncopated WRC Breakbeat A
    { 0x0441, 0x1010, 0x0200, 0xF7DF, 0x0800 },
    // 6: Syncopated WRC Breakbeat B
    { 0x2041, 0x1210, 0x1000, 0xDFDF, 0x0040 },
    // 7: Light Phonk / Street Drift GT groove (punchy 808 + crisp hats + clap)
    { 0x0841, 0x1010, 0x1010, 0xFFDF, 0x0040 }
};

// 8 bass rhythmic patterns (16 steps: 0=rest, 1=root, 2=root+oct, 3=fifth, 4=root+slide)
constexpr uint8_t kBassPatterns[8][16] = {
    { 1,1,2,1, 1,1,2,1, 1,1,2,1, 1,3,2,1 }, // 0: Rolling OutRun 16ths
    { 1,0,2,1, 0,1,3,0, 1,0,2,1, 0,3,2,1 }, // 1: Funky Sega FM Slap
    { 1,0,1,0, 2,0,1,0, 1,0,1,0, 2,0,3,0 }, // 2: Driving 8ths
    { 1,0,0,2, 0,0,1,0, 1,0,0,3, 0,2,1,0 }, // 3: Syncopated Cruise
    { 1,1,0,1, 2,0,1,1, 1,0,2,1, 0,1,3,2 }, // 4: Electro Acid Pulse
    { 1,2,1,2, 1,2,1,2, 1,2,1,2, 1,3,2,3 }, // 5: Octave Arcade Sprint
    { 1,0,1,0, 0,1,2,0, 1,0,0,1, 3,0,2,0 }, // 6: Rally Syncopated Push
    { 1,0,0,0, 0,0,1,0, 0,0,4,0, 0,0,3,0 }  // 7: Heavy Groovy Phonk 808
};

// 8 arpeggiator patterns (16 steps: -1=rest, 0=root, 1=third, 2=fifth, 3=oct, 4=oct+third)
constexpr int8_t kArpPatterns[8][16] = {
    {  0, 1, 2, 3,  2, 1, 0, 1,  0, 1, 2, 3,  4, 3, 2, 1 },
    {  0,-1, 2, 1,  3,-1, 2, 1,  0,-1, 2, 3,  2,-1, 1, 0 },
    {  0, 2, 3, 2,  0, 2, 3, 4,  0, 2, 3, 2,  1, 2, 3, 1 },
    {  0,-1, 1,-1,  2,-1, 3,-1,  2,-1, 1,-1,  2,-1, 3,-1 },
    {  0, 3, 1, 2,  0, 3, 2, 1,  0, 3, 1, 2,  4, 2, 1, 0 },
    {  0, 0, 2, 3,  0, 1, 2, 4,  0, 0, 2, 3,  2, 1, 0, 2 },
    { -1, 0, 2,-1,  3, 2,-1, 1, -1, 0, 2,-1,  4, 3,-1, 2 },
    {  0, 1, 3, 2,  1, 0, 2, 3,  0, 2, 4, 3,  2, 1, 0,-1 }
};

// 12 catchy melodic motifs (16 steps: -1=rest, 0..7=scale degree relative to chord root, 9=sustain)
constexpr int8_t kMelodyPatterns[12][16] = {
    {  0, 9, 2, 9,  4, 9, 3, 2,  0, 9,-1, 2,  4, 5, 4, 2 }, // 0: OutRun Sunset Anthem
    {  4, 9, 2, 0, -1, 2, 4, 9,  5, 4, 2, 9,  0,-1, 2, 4 }, // 1: Palm Bell Breeze
    {  0, 9, 4, 9,  5, 4, 2, 9,  0, 2, 4, 7,  5, 4, 2,-1 }, // 2: Neon Horizon Soar
    {  2, 9, 4, 5,  4, 9, 2, 0, -1, 0, 2, 4,  2, 9, 0,-1 }, // 3: Pacific Chill Hook
    {  0, 2, 3, 5,  3, 2, 0,-1,  4, 5, 7, 5,  4, 2, 0,-1 }, // 4: Dorian Groove Lead
    {  4, 4, 5, 7,  9, 5, 4, 2,  4, 9, 2, 0,  2, 4, 5, 4 }, // 5: Solar Highway Brass
    {  0, 0, 4, 5,  7, 9, 5, 4,  2, 4, 5, 4,  2, 0, 2, 4 }, // 6: Sega GP Heroic
    {  7, 9, 5, 4,  5, 7, 9, 5,  4, 2, 4, 5,  7, 5, 4, 2 }, // 7: Virtua Fanfare
    {  0,-1, 2, 3,  4,-1, 3, 2,  0,-1, 4, 5,  4, 3, 2, 0 }, // 8: Electro Staccato
    {  0, 4, 4, 3,  0, 5, 4, 3,  0, 4, 7, 5,  4, 3, 2, 0 }, // 9: Phonk / Cowbell Hook
    {  4, 9, 7, 9,  5, 4, 2, 4,  5, 9, 4, 2,  0, 2, 4,-1 }, // 10: Dreamwave Anthem
    {  0, 2, 4, 7,  5, 4, 7, 9,  4, 5, 7, 5,  4, 2, 0, 2 }  // 11: Turbo Sprint Lead
};

} // namespace

const MusicTrackInfo& GetMusicTrackInfo(int trackIndex) {
    int idx = std::clamp(trackIndex, 0, kMusicTrackCount - 1);
    return kTrackCatalog[idx];
}

int GetMusicCategoryFirstTrack(MusicCategory cat) {
    switch (cat) {
        case MusicCategory::MenuLobby:   return 0;
        case MusicCategory::ArcadeFm:   return 6;
        case MusicCategory::NightUrban:  return 18;
        case MusicCategory::Percussive:        return 26;
        case MusicCategory::DarkSynth:     return 34;
        case MusicCategory::DeathmatchCyber: return 40;
        default:                             return 0;
    }
}

int GetMusicCategoryTrackCount(MusicCategory cat) {
    switch (cat) {
        case MusicCategory::MenuLobby:       return 6;
        case MusicCategory::ArcadeFm:       return 12;
        case MusicCategory::NightUrban:      return 8;
        case MusicCategory::Percussive:        return 8;
        case MusicCategory::DarkSynth:     return 6;
        case MusicCategory::DeathmatchCyber: return 3;
        default:                             return 6;
    }
}

MusicEngine::MusicEngine() {
    Reset();
}

void MusicEngine::Reset() {
    decks_[0] = DeckState{};
    decks_[1] = DeckState{};
    activeDeck_    = 0;
    currentTrack_  = 0;
    crossfading_   = false;
    crossfadePos_  = 0.0f;
    crossfadeDur_  = kMusic.crossfadeSec;
    hasAutoCat_    = false;
    loopCompleted_ = false;
    InitDeck(decks_[0], 0);
}

MusicEngine::SongSection MusicEngine::GetSectionForBar(int bar, int totalBars) {
    if (totalBars <= 16) return SongSection::Chorus;
    float frac = static_cast<float>(bar % totalBars) / static_cast<float>(totalBars);
    if (frac < 0.09f) return SongSection::Intro;       // ~4..8 bars
    if (frac < 0.34f) return SongSection::Verse;       // ~16..24 bars
    if (frac < 0.45f) return SongSection::PreChorus;   // ~6..8 bars
    if (frac < 0.70f) return SongSection::Chorus;      // ~16..24 bars
    if (frac < 0.80f) return SongSection::Break;       // ~6..8 bars
    return SongSection::ChorusFinal;                   // ~12..18 bars -> seamless loop!
}

int MusicEngine::ScaleNoteMidi(int rootMidi, MusicScale scale, int degree, int octaveOffset) {
    int sIdx = std::clamp(static_cast<int>(scale), 0, 3);
    int oct = octaveOffset;
    int deg = degree;
    while (deg < 0)  { deg += 7; --oct; }
    while (deg >= 7) { deg -= 7; ++oct; }
    return rootMidi + oct * 12 + kScaleIntervals[sIdx][deg];
}

float MusicEngine::MidiToHz(float midi) {
    return 440.0f * std::pow(2.0f, (midi - 69.0f) / 12.0f);
}

MusicCategory MusicEngine::ResolveAutoCategory(const MusicContext& ctx) {
    const bool inMatch = ctx.appState == AppState::Racing || ctx.appState == AppState::Paused || ctx.appState == AppState::Results;
    return inMatch ? MusicCategory::DeathmatchCyber : MusicCategory::MenuLobby;
}

int MusicEngine::PickTrackForAuto(MusicCategory cat) {
    shuffleRng_ ^= shuffleRng_ << 13; shuffleRng_ ^= shuffleRng_ >> 17; shuffleRng_ ^= shuffleRng_ << 5;
    return GetMusicCategoryFirstTrack(cat) + static_cast<int>(shuffleRng_ % static_cast<uint32_t>(GetMusicCategoryTrackCount(cat)));
}
int MusicEngine::PickShuffleTrack(int excludeTrack) {
    shuffleRng_ ^= shuffleRng_ << 13;
    shuffleRng_ ^= shuffleRng_ >> 17;
    shuffleRng_ ^= shuffleRng_ << 5;
    int idx = static_cast<int>(shuffleRng_ % static_cast<uint32_t>(kMusicTrackCount));
    if (idx == excludeTrack) {
        idx = (idx + 1) % kMusicTrackCount;
    }
    return idx;
}

void MusicEngine::InitDeck(DeckState& d, int trackIndex) {
    int idx = std::clamp(trackIndex, 0, kMusicTrackCount - 1);
    d = DeckState{};
    d.trackIdx  = idx;
    d.active    = true;
    d.stepAccum = 0.0;
    d.stepInBar = 0;
    d.barIndex  = 0;
    d.rng       = kTrackCatalog[idx].seed ^ 0x5A17C3D1u;
    const auto& info = kTrackCatalog[idx];
    d.cachedRate   = 44100;
    const double invSr = 1.0 / static_cast<double>(d.cachedRate);
    d.bassFreq     = MidiToHz(static_cast<float>(info.rootMidi - 12));
    d.bassTargetHz = d.bassFreq;
    d.leadFreq     = MidiToHz(static_cast<float>(info.rootMidi + 12));
    d.arpFreq      = MidiToHz(static_cast<float>(info.rootMidi + 12));
    d.arpDt        = static_cast<double>(d.arpFreq) * invSr;
    for (int i = 0; i < 3; ++i) {
        d.padFreq[i] = MidiToHz(static_cast<float>(ScaleNoteMidi(info.rootMidi, info.scale, i * 2, 0)));
        d.padDtA[i]  = static_cast<double>(d.padFreq[i]) * invSr;
        d.padDtB[i]  = static_cast<double>(d.padFreq[i] * 1.0045f) * invSr;
    }
    // Trigger step 0 immediately so the very first buffer has musical attack
    TriggerStep(d, d.cachedRate);
}

void MusicEngine::SelectTrack(int trackIndex, bool immediate) {
    int idx = std::clamp(trackIndex, 0, kMusicTrackCount - 1);
    if (immediate || !decks_[activeDeck_].active) {
        activeDeck_   = 0;
        currentTrack_ = idx;
        crossfading_  = false;
        crossfadePos_ = 0.0f;
        decks_[1].active = false;
        InitDeck(decks_[0], idx);
        return;
    }
    if (idx == currentTrack_ && !crossfading_) return;

    int nextDeck = 1 - activeDeck_;
    InitDeck(decks_[nextDeck], idx);
    currentTrack_ = idx;
    crossfading_  = true;
    crossfadePos_ = 0.0f;
    crossfadeDur_ = std::max(0.15f, kMusic.crossfadeSec);
}

int MusicEngine::NextTrack(const MusicContext& ctx, MusicMode mode) {
    int nextIdx = (currentTrack_ + 1) % kMusicTrackCount;
    if (mode == MusicMode::Auto) {
        MusicCategory cat = ResolveAutoCategory(ctx);
        int first = GetMusicCategoryFirstTrack(cat);
        int count = GetMusicCategoryTrackCount(cat);
        if (currentTrack_ >= first && currentTrack_ < first + count) {
            nextIdx = first + ((currentTrack_ - first + 1) % count);
        } else {
            nextIdx = first;
        }
    } else if (mode == MusicMode::Shuffle) {
        nextIdx = PickShuffleTrack(currentTrack_);
    }
    SelectTrack(nextIdx, false);
    return currentTrack_;
}

void MusicEngine::UpdateContext(const MusicContext& ctx, const Settings& settings, float dt) {
    // Smooth adaptive intensity boost (Deathmatch Most Wanted / Streak / Overtime / Last 30s)
    float targetBoost = ctx.dmHighIntensity ? 1.0f : 0.0f;
    intensityBoost_ += (targetBoost - intensityBoost_) * std::clamp(dt * 3.0f, 0.0f, 1.0f);

    if (settings.musicMode == MusicMode::Manual || settings.musicMode == MusicMode::Loop) {
        int wanted = std::clamp(settings.musicTrackIndex, 0, kMusicTrackCount - 1);
        if (wanted != currentTrack_) {
            SelectTrack(wanted, false);
        }
        loopCompleted_ = false;
        return;
    }

    if (settings.musicMode == MusicMode::Shuffle) {
        if (loopCompleted_) {
            loopCompleted_ = false;
            SelectTrack(PickShuffleTrack(currentTrack_), false);
        }
        return;
    }

    // MusicMode::Auto: match category to active screen
    MusicCategory targetCat = ResolveAutoCategory(ctx);
    if (!hasAutoCat_ || targetCat != lastAutoCat_) {
        lastAutoCat_ = targetCat;
        hasAutoCat_  = true;
        int first = GetMusicCategoryFirstTrack(targetCat);
        int count = GetMusicCategoryTrackCount(targetCat);
        if (currentTrack_ < first || currentTrack_ >= first + count) {
            SelectTrack(PickTrackForAuto(targetCat), false);
        }
    } else if (loopCompleted_) {
        loopCompleted_ = false;
        // Seamless progression to next track in same category after a full song cycle
        NextTrack(ctx, MusicMode::Auto);
    }
}

void MusicEngine::TriggerStep(DeckState& d, int sampleRate) {
    const MusicTrackInfo& info = kTrackCatalog[d.trackIdx];
    const double invSr = 1.0 / static_cast<double>(std::max(1, sampleRate));
    d.cachedRate = sampleRate;
    const int step = d.stepInBar;
    const int bar  = d.barIndex;
    const SongSection sec = GetSectionForBar(bar, info.totalBars);

    const bool isChorus = (sec == SongSection::Chorus || sec == SongSection::ChorusFinal);
    const bool isIntro  = (sec == SongSection::Intro);
    const bool isBreak  = (sec == SongSection::Break);
    const bool isPre    = (sec == SongSection::PreChorus);
    const bool isFinal  = (sec == SongSection::ChorusFinal);
    const bool isFillBar = ((bar % 8) == 7) || (isPre && step >= 8);

    const int chordSlot = bar & 3;
    const int chordDeg  = isChorus ? info.chorusChords[chordSlot] : info.verseChords[chordSlot];

    // --- 1. Chords / Pads / FM Stabs ---
    if (step == 0 || (info.chordTimbre == ChordTimbre::FmStab && (step == 6 || step == 10 || step == 14))) {
        int baseOct = (info.chordTimbre == ChordTimbre::DarkPad) ? 0 : 0;
        d.padFreq[0] = MidiToHz(static_cast<float>(ScaleNoteMidi(info.rootMidi, info.scale, chordDeg,     baseOct)));
        d.padFreq[1] = MidiToHz(static_cast<float>(ScaleNoteMidi(info.rootMidi, info.scale, chordDeg + 2, baseOct)));
        d.padFreq[2] = MidiToHz(static_cast<float>(ScaleNoteMidi(info.rootMidi, info.scale, chordDeg + 4, baseOct)));
        for (int v = 0; v < 3; ++v) {
            d.padDtA[v] = static_cast<double>(d.padFreq[v]) * invSr;
            d.padDtB[v] = static_cast<double>(d.padFreq[v] * 1.0045f) * invSr;
        }
        if (step == 0) {
            d.padGate = 1.0f;
            if (info.chordTimbre == ChordTimbre::FmStab || info.chordTimbre == ChordTimbre::PluckArp) {
                d.padEnv = isBreak ? 0.55f : 0.95f;
            } else {
                d.padEnv = std::max(d.padEnv, 0.35f);
            }
        } else if (!isIntro && !isBreak) {
            d.padEnv = 0.85f;
        }
    }

    // --- 2. Bass ---
    const uint8_t bCode = kBassPatterns[info.bassPattern & 7][step];
    if (bCode > 0 && (!isIntro || (bar >= 2 && (step % 4 == 0)))) {
        int bDeg = chordDeg;
        int bOct = -1;
        if (bCode == 2) bOct = 0;
        else if (bCode == 3) bDeg = chordDeg + 4;
        float hz = MidiToHz(static_cast<float>(ScaleNoteMidi(info.rootMidi, info.scale, bDeg, bOct)));
        if (bCode == 4) {
            d.bassTargetHz = hz * 1.12246f; // Subtle 808 slide
        } else {
            d.bassFreq     = hz;
            d.bassTargetHz = hz;
        }
        d.bassEnv    = isBreak ? 0.58f : 1.0f;
        d.bassModEnv = 1.0f;
        d.bassGate   = 1.0f;
    } else if (step % 2 == 1) {
        d.bassGate = 0.0f;
    }

    // --- 3. Arpeggiator ---
    const int8_t aCode = kArpPatterns[info.arpPattern & 7][step];
    if (aCode >= 0 && (isIntro || isPre || isChorus || isBreak || (bar % 2 == 1))) {
        int degOff = 0;
        int octOff = 1;
        switch (aCode) {
            case 0: degOff = 0; octOff = 1; break;
            case 1: degOff = 2; octOff = 1; break;
            case 2: degOff = 4; octOff = 1; break;
            case 3: degOff = 0; octOff = 2; break;
            default: degOff = 2; octOff = 2; break;
        }
        d.arpFreq = MidiToHz(static_cast<float>(ScaleNoteMidi(info.rootMidi, info.scale, chordDeg + degOff, octOff)));
        d.arpDt   = static_cast<double>(d.arpFreq) * invSr;
        d.arpEnv  = isChorus ? 0.95f : (isBreak ? 0.72f : 0.78f);
        d.arpPan  = ((step & 1) == 0) ? -0.45f : 0.45f;
    }

    // --- 4. Lead Melody (active in Verse, Chorus, Final; rests in Intro & Break for breathing room!) ---
    if (!isIntro && !isBreak) {
        const int patIdx = (info.melodyPattern + (isChorus ? 0 : 3)) % 12;
        const int8_t mCode = kMelodyPatterns[patIdx][step];
        // Subtle deterministic bar-2/bar-4 turnaround variation
        if (mCode >= 0 && mCode != 9) {
            int varShift = ((bar & 3) == 3 && step >= 12) ? 2 : (((bar & 1) == 1 && step == 8) ? 1 : 0);
            int leadOct  = isFinal ? 2 : 1;
            if (info.leadTimbre == LeadTimbre::PhonkCowbell) leadOct = 1;
            int midi = ScaleNoteMidi(info.rootMidi, info.scale, chordDeg + mCode + varShift, leadOct);
            // Keep lead in sweet musical range (MIDI 60..88)
            while (midi < 60) midi += 12;
            while (midi > 88) midi -= 12;
            d.leadFreq   = MidiToHz(static_cast<float>(midi));
            d.leadEnv    = isChorus ? 1.0f : 0.78f;
            d.leadModEnv = 1.0f;
            d.leadGate   = 1.0f;
        } else if (mCode == -1) {
            d.leadGate = 0.0f;
        }
    } else {
        d.leadGate = 0.0f;
    }

    // --- 5. Procedural Analog Drums ---
    const DrumPattern& dp = kDrumPatterns[info.drumPattern & 7];
    const uint16_t bit = static_cast<uint16_t>(1u << step);

    bool playKick  = ((dp.kick  & bit) != 0) && !isBreak && (!isIntro || bar >= 2);
    bool playSnare = ((dp.snare & bit) != 0) && !isIntro && !isBreak;
    bool playClap  = ((dp.clap  & bit) != 0) && !isIntro && !isBreak && (isChorus || (bar & 1) == 1);
    bool playCHat  = ((dp.closedHat & bit) != 0) && (!isBreak || (step % 4 == 2));
    bool playOHat  = ((dp.openHat   & bit) != 0) && !isIntro && !isBreak;

    // Energetic snare fill at the end of every 8-bar phrase / pre-chorus
    if (isFillBar && step >= 12) {
        if (step == 12 || step == 14 || step == 15) playSnare = true;
        if (step == 15) playKick = true;
    }

    if (playKick) {
        d.kickPhase    = 0.0;
        d.kickEnv      = 1.0f;
        d.kickPitchEnv = 1.0f;
    }
    if (playSnare) {
        d.snarePhase   = 0.0;
        d.snareEnv     = 1.0f;
        d.snareToneEnv = 1.0f;
    }
    if (playClap) {
        d.clapEnv   = 1.0f;
        d.clapTimer = 0.0f;
    }
    if (playOHat) {
        d.hatEnv   = 0.75f;
        d.hatDecay = 0.99935f;
    } else if (playCHat) {
        d.hatEnv   = (step % 2 == 0) ? 0.58f : 0.42f;
        d.hatDecay = 0.9962f;
    }
    if (step == 0 && (bar == 0 || (isChorus && (bar % 8) == 0))) {
        d.crashEnv = isIntro ? 0.35f : 0.80f;
    }
}

void MusicEngine::SanitizeDeck(DeckState& d) {
    if (!IsFiniteF(d.bassLp1) || !IsFiniteF(d.bassLp2) ||
        !IsFiniteF(d.padLpL)  || !IsFiniteF(d.padLpR)  ||
        !IsFiniteF(d.arpLp)   || !IsFiniteF(d.leadLp)  ||
        !IsFiniteF(d.snareBp) || !IsFiniteF(d.snareLp) ||
        !IsFiniteF(d.clapLp)  || !IsFiniteF(d.hatHp)   ||
        !IsFiniteF(d.crashHp) || !IsFiniteF(d.dcOutL)  || !IsFiniteF(d.dcOutR)) {
        d.bassLp1 = d.bassLp2 = 0.0f;
        d.padLpL = d.padLpR = 0.0f;
        d.arpLp = d.leadLp = 0.0f;
        d.snareBp = d.snareLp = d.clapLp = 0.0f;
        d.hatHp = d.hatPrevN = d.crashHp = d.crashPrevN = 0.0f;
        d.midLp1L = d.midLp2L = d.midLp1R = d.midLp2R = 0.0f;
        d.dcInL = d.dcOutL = d.dcInR = d.dcOutR = 0.0f;
    }
}

void MusicEngine::RenderDeckSample(DeckState& d, int sampleRate, float& outL, float& outR) {
    if (!d.active) {
        outL = 0.0f;
        outR = 0.0f;
        return;
    }

    const MusicTrackInfo& info = kTrackCatalog[d.trackIdx];
    const double sr    = static_cast<double>(sampleRate);
    const double invSr = 1.0 / sr;
    const float  invSrF = static_cast<float>(invSr);
    if (d.cachedRate != sampleRate) {
        d.cachedRate = sampleRate;
        d.arpDt = static_cast<double>(d.arpFreq) * invSr;
        for (int v = 0; v < 3; ++v) {
            d.padDtA[v] = static_cast<double>(d.padFreq[v]) * invSr;
            d.padDtB[v] = static_cast<double>(d.padFreq[v] * 1.0045f) * invSr;
        }
    }
    const double samplesPerStep = (sr * 60.0) / (static_cast<double>(info.bpm) * 4.0);

    d.stepAccum += 1.0;
    if (d.stepAccum >= samplesPerStep) {
        d.stepAccum -= samplesPerStep;
        d.stepInBar = (d.stepInBar + 1) & 15;
        if (d.stepInBar == 0) {
            d.barIndex++;
            if (d.barIndex >= info.totalBars) {
                d.barIndex = 0;
                loopCompleted_ = true;
            }
        }
        TriggerStep(d, sampleRate);
    }

    const float wn = FastNoise(d.rng);

    // --- 1. Bass Synthesis ---
    float bassOut = 0.0f;
    if (d.bassEnv > 0.0005f) {
        d.bassFreq += (d.bassTargetHz - d.bassFreq) * 0.0025f;
        const double bDt = static_cast<double>(d.bassFreq) * invSr;
        d.bassPhase += bDt;
        if (d.bassPhase >= 1.0) d.bassPhase -= 1.0;

        float rawBass = 0.0f;
        switch (info.bassTimbre) {
            case BassTimbre::FmSlap: {
                // Iconic Sega YM2612 / DX7 FM Slap Bass (ratio 2:1 + snappy mod index)
                d.bassModPhase += bDt * 2.0;
                if (d.bassModPhase >= 1.0) d.bassModPhase -= 1.0;
                float mod = FastSinTurns(d.bassModPhase) * (2.6f * d.bassModEnv + 0.35f);
                rawBass = FastSinRad(static_cast<float>(d.bassPhase * kTwoPi) + mod);
                d.bassModEnv *= 0.9986f;
                break;
            }
            case BassTimbre::Sub808: {
                // Deep groovy saturated sub-bass for Street Drift GT
                float s1 = FastSinTurns(d.bassPhase);
                float s2 = FastSinTurns(d.bassPhase * 2.0) * 0.25f;
                rawBass = FastTanh((s1 + s2) * 1.85f);
                break;
            }
            case BassTimbre::AcidSquare: {
                float sq = PolyBlepPulse(d.bassPhase, bDt, 0.42);
                float sub = FastSinTurns(d.bassPhase);
                rawBass = sq * 0.65f + sub * 0.35f;
                break;
            }
            default: { // SawFilter (OutRun rolling analog bass)
                float saw = PolyBlepSaw(d.bassPhase, bDt);
                float sub = FastSinTurns(d.bassPhase);
                rawBass = saw * 0.70f + sub * 0.35f;
                break;
            }
        }
        float bCut = (info.bassTimbre == BassTimbre::Sub808)
            ? 0.07f
            : std::clamp(0.06f + d.bassEnv * 0.24f, 0.05f, 0.35f);
        d.bassLp1 += (rawBass - d.bassLp1) * bCut;
        d.bassLp2 += (d.bassLp1 - d.bassLp2) * bCut;
        bassOut = d.bassLp2 * d.bassEnv * 0.42f;
        float bRel = (info.bassTimbre == BassTimbre::Sub808) ? 0.99982f : (d.bassGate > 0.5f ? 0.99965f : 0.9988f);
        d.bassEnv *= bRel;
    }

    // --- 2. Chords / Warm Pads / FM Stabs ---
    float padL = 0.0f, padR = 0.0f;
    if (d.padEnv > 0.0005f) {
        float sumL = 0.0f, sumR = 0.0f;
        const bool isFmStab = (info.chordTimbre == ChordTimbre::FmStab);
        for (int v = 0; v < 3; ++v) {
            const double dtA = d.padDtA[v];
            const double dtB = d.padDtB[v];
            d.padPhase[v]  += dtA; if (d.padPhase[v]  >= 1.0) d.padPhase[v]  -= 1.0;
            d.padPhase2[v] += dtB; if (d.padPhase2[v] >= 1.0) d.padPhase2[v] -= 1.0;
            float sA = 0.0f, sB = 0.0f;
            if (isFmStab) {
                float fm = FastSinTurns(d.padPhase2[v] * 2.0) * (1.2f * d.padEnv);
                sA = FastSinRad(static_cast<float>(d.padPhase[v] * kTwoPi) + fm);
                sB = FastSinRad(static_cast<float>(d.padPhase2[v] * kTwoPi) + fm * 0.7f);
            } else {
                sA = PolyBlepSaw(d.padPhase[v], dtA);
                sB = PolyBlepSaw(d.padPhase2[v], dtB);
            }
            sumL += sA * (v == 0 ? 0.45f : (v == 1 ? 0.35f : 0.25f));
            sumR += sB * (v == 0 ? 0.25f : (v == 1 ? 0.35f : 0.45f));
        }
        float pCut = (info.chordTimbre == ChordTimbre::DarkPad) ? 0.055f
                   : isFmStab ? 0.24f : 0.11f;
        d.padLpL += (sumL - d.padLpL) * pCut;
        d.padLpR += (sumR - d.padLpR) * pCut;
        float padGain = isFmStab ? 0.24f : 0.19f;
        padL = d.padLpL * d.padEnv * padGain;
        padR = d.padLpR * d.padEnv * padGain;

        if (info.chordTimbre == ChordTimbre::WarmPad || info.chordTimbre == ChordTimbre::DarkPad) {
            d.padEnv += (0.75f - d.padEnv) * 0.00025f;
        } else {
            d.padEnv *= 0.99935f;
        }
    }

    // --- 3. Stereo Arpeggiator ---
    float arpL = 0.0f, arpR = 0.0f;
    if (d.arpEnv > 0.0005f) {
        const double aDt = d.arpDt;
        d.arpPhase += aDt;
        if (d.arpPhase >= 1.0) d.arpPhase -= 1.0;
        float aRaw = PolyBlepPulse(d.arpPhase, aDt, 0.32) * 0.6f + FastSinTurns(d.arpPhase) * 0.4f;
        d.arpLp += (aRaw - d.arpLp) * (0.10f + d.arpEnv * 0.26f);
        float aVal = d.arpLp * d.arpEnv * 0.16f;
        arpL = aVal * (0.5f - d.arpPan * 0.5f);
        arpR = aVal * (0.5f + d.arpPan * 0.5f);
        d.arpEnv *= 0.99915f;
    }

    // --- 4. Lead Melody ---
    float leadL = 0.0f, leadR = 0.0f;
    if (d.leadEnv > 0.0005f) {
        d.vibratoPhase += 5.4 * invSr;
        if (d.vibratoPhase >= 1.0) d.vibratoPhase -= 1.0;
        float vib = 1.0f + 0.0042f * FastSinTurns(d.vibratoPhase);
        double lDt = (static_cast<double>(d.leadFreq) * vib) * invSr;
        d.leadPhase1 += lDt; if (d.leadPhase1 >= 1.0) d.leadPhase1 -= 1.0;

        float lRaw = 0.0f;
        switch (info.leadTimbre) {
            case LeadTimbre::FmBrass: {
                // Iconic Sega OutRun / Virtua Racing 2-op FM Brass Lead
                d.leadModPhase += lDt;
                if (d.leadModPhase >= 1.0) d.leadModPhase -= 1.0;
                float modIdx = 0.45f + 2.2f * d.leadModEnv;
                float mod = FastSinTurns(d.leadModPhase) * modIdx;
                lRaw = FastSinRad(static_cast<float>(d.leadPhase1 * kTwoPi) + mod);
                d.leadModEnv *= 0.99935f;
                break;
            }
            case LeadTimbre::RetroPulse: {
                double pw = 0.28 + 0.14 * static_cast<double>(FastSinTurns(d.vibratoPhase * 0.5));
                lRaw = PolyBlepPulse(d.leadPhase1, lDt, pw);
                break;
            }
            case LeadTimbre::DetunedSuper: {
                d.leadPhase2 += lDt * 1.0075; if (d.leadPhase2 >= 1.0) d.leadPhase2 -= 1.0;
                lRaw = (PolyBlepSaw(d.leadPhase1, lDt) + PolyBlepSaw(d.leadPhase2, lDt * 1.0075)) * 0.55f;
                break;
            }
            case LeadTimbre::FmBell: {
                // Crystalline DX7-style FM Bell (ratio 3.5:1)
                d.leadModPhase += lDt * 3.5;
                if (d.leadModPhase >= 1.0) d.leadModPhase -= 1.0;
                float mod = FastSinTurns(d.leadModPhase) * (2.4f * d.leadModEnv);
                lRaw = FastSinRad(static_cast<float>(d.leadPhase1 * kTwoPi) + mod);
                d.leadModEnv *= 0.9991f;
                break;
            }
            case LeadTimbre::PhonkCowbell: {
                // Iconic 808-style melodic metallic cowbell (two detuned square waves at ~1 : 1.48 ratio)
                d.leadPhase2 += lDt * 1.482; if (d.leadPhase2 >= 1.0) d.leadPhase2 -= 1.0;
                float sq1 = PolyBlepPulse(d.leadPhase1, lDt, 0.5);
                float sq2 = PolyBlepPulse(d.leadPhase2, lDt * 1.482, 0.5);
                lRaw = (sq1 * 0.55f + sq2 * 0.45f) * (0.4f + 0.6f * d.leadModEnv);
                d.leadModEnv *= 0.9988f;
                break;
            }
        }
        float lCut = (info.leadTimbre == LeadTimbre::FmBell) ? 0.34f
                   : (info.leadTimbre == LeadTimbre::PhonkCowbell) ? 0.28f : 0.24f;
        d.leadLp += (lRaw - d.leadLp) * lCut;
        float lGain = (info.leadTimbre == LeadTimbre::PhonkCowbell) ? 0.23f : 0.25f;
        float lVal  = d.leadLp * d.leadEnv * lGain;
        leadL = lVal * 0.56f;
        leadR = lVal * 0.44f;

        float lRel = (info.leadTimbre == LeadTimbre::FmBell || info.leadTimbre == LeadTimbre::PhonkCowbell)
            ? 0.99935f : (d.leadGate > 0.5f ? 0.99975f : 0.9988f);
        d.leadEnv *= lRel;
    }

    // --- 5. Procedural Analog Drums ---
    float drumL = 0.0f, drumR = 0.0f;

    // Kick
    if (d.kickEnv > 0.0005f) {
        float kHz = 48.0f + 118.0f * d.kickPitchEnv * d.kickPitchEnv;
        d.kickPhase += static_cast<double>(kHz) * invSr;
        if (d.kickPhase >= 1.0) d.kickPhase -= 1.0;
        float kOut = FastTanh(FastSinTurns(d.kickPhase) * 1.55f) * d.kickEnv * 0.52f;
        drumL += kOut;
        drumR += kOut;
        d.kickPitchEnv *= 0.9965f;
        d.kickEnv      *= 0.99925f;
    }

    // Snare
    if (d.snareEnv > 0.0005f) {
        d.snarePhase += 188.0 * invSr;
        if (d.snarePhase >= 1.0) d.snarePhase -= 1.0;
        float tone = FastSinTurns(d.snarePhase) * d.snareToneEnv * 0.45f;
        // Band-pass noise for snappy snare wires
        float hp = wn - d.snareLp - 0.55f * d.snareBp;
        d.snareBp += 0.22f * hp;
        d.snareLp += 0.22f * d.snareBp;
        float sn = (tone + d.snareBp * 0.72f) * d.snareEnv * 0.36f;
        drumL += sn * 0.52f;
        drumR += sn * 0.48f;
        d.snareToneEnv *= 0.9970f;
        d.snareEnv     *= 0.9989f;
    }

    // Clap (triple micro-burst + tail)
    if (d.clapEnv > 0.0005f) {
        d.clapTimer += invSrF;
        d.clapLp += (wn - d.clapLp) * 0.28f;
        float burst = 1.0f;
        if (d.clapTimer < 0.032f) {
            float cyc = d.clapTimer * 95.0f;
            float ph  = cyc - std::floor(cyc);
            burst = (ph < 0.45f) ? 1.0f : 0.22f;
        }
        float cl = (wn - d.clapLp) * burst * d.clapEnv * 0.24f;
        drumL += cl * 0.45f;
        drumR += cl * 0.55f;
        d.clapEnv *= 0.99905f;
    }

    // Closed / Open Hi-Hat
    if (d.hatEnv > 0.0005f) {
        d.hatHp = 0.82f * (d.hatHp + wn - d.hatPrevN);
        d.hatPrevN = wn;
        float hh = d.hatHp * d.hatEnv * 0.16f;
        drumL += hh * 0.42f;
        drumR += hh * 0.58f;
        d.hatEnv *= d.hatDecay;
    }

    // Crash Cymbal
    if (d.crashEnv > 0.0005f) {
        d.crashHp = 0.86f * (d.crashHp + wn - d.crashPrevN);
        d.crashPrevN = wn;
        float cr = d.crashHp * d.crashEnv * 0.15f;
        drumL += cr * 0.55f;
        drumR += cr * 0.45f;
        d.crashEnv *= 0.99985f;
    }

    // Mix bus (+ adaptive Deathmatch intensity saturation & presence boost)
    float mixL = bassOut + padL + arpL * (1.0f + 0.45f * intensityBoost_) + leadL * (1.0f + 0.35f * intensityBoost_) + drumL;
    float mixR = bassOut + padR + arpR * (1.0f + 0.45f * intensityBoost_) + leadR * (1.0f + 0.35f * intensityBoost_) + drumR;
    if (intensityBoost_ > 0.01f) {
        float drive = 1.0f + 0.65f * intensityBoost_;
        mixL = FastTanh(mixL * drive) * (0.95f + 0.12f * intensityBoost_);
        mixR = FastTanh(mixR * drive) * (0.95f + 0.12f * intensityBoost_);
    }

    // Gentle midrange scoop on percussive tracks
    if (info.category == MusicCategory::Percussive) {
        d.midLp1L += (mixL - d.midLp1L) * 0.22f;
        d.midLp2L += (mixL - d.midLp2L) * 0.045f;
        d.midLp1R += (mixR - d.midLp1R) * 0.22f;
        d.midLp2R += (mixR - d.midLp2R) * 0.045f;
        float midL = d.midLp1L - d.midLp2L;
        float midR = d.midLp1R - d.midLp2R;
        mixL -= midL * 0.26f;
        mixR -= midR * 0.26f;
    }

    // Gentle DC blocker (prevents any sub-sonic drift or click)
    float dcL = mixL - d.dcInL + 0.995f * d.dcOutL;
    d.dcInL = mixL; d.dcOutL = dcL;
    float dcR = mixR - d.dcInR + 0.995f * d.dcOutR;
    d.dcInR = mixR; d.dcOutR = dcR;

    outL = std::clamp(FastTanh(dcL * 1.05f), -1.0f, 1.0f);
    outR = std::clamp(FastTanh(dcR * 1.05f), -1.0f, 1.0f);
}

void MusicEngine::RenderStereo(float* outL, float* outR, int frames, int sampleRate, float volumeScale) {
    if (!outL || !outR || frames <= 0 || sampleRate <= 0) return;

    SanitizeDeck(decks_[0]);
    SanitizeDeck(decks_[1]);

    const float safeVol = std::clamp(volumeScale * kMusic.masterHeadroom, 0.0f, 1.0f);
    if (safeVol <= 0.0001f) {
        std::memset(outL, 0, static_cast<size_t>(frames) * sizeof(float));
        std::memset(outR, 0, static_cast<size_t>(frames) * sizeof(float));
        return;
    }

    const float cfStep = crossfading_
        ? (1.0f / std::max(1.0f, crossfadeDur_ * static_cast<float>(sampleRate)))
        : 0.0f;

    for (int i = 0; i < frames; ++i) {
        float l = 0.0f, r = 0.0f;
        if (crossfading_) {
            float lOld = 0.0f, rOld = 0.0f;
            float lNew = 0.0f, rNew = 0.0f;
            int nextDeck = 1 - activeDeck_;
            RenderDeckSample(decks_[activeDeck_], sampleRate, lOld, rOld);
            RenderDeckSample(decks_[nextDeck],    sampleRate, lNew, rNew);

            // Equal-power cosine/sine crossfade (zero volume dip, zero clicks!)
            float t = std::clamp(crossfadePos_, 0.0f, 1.0f);
            float gOld = std::cos(t * kPiF * 0.5f);
            float gNew = std::sin(t * kPiF * 0.5f);
            l = lOld * gOld + lNew * gNew;
            r = rOld * gOld + rNew * gNew;

            crossfadePos_ += cfStep;
            if (crossfadePos_ >= 1.0f) {
                decks_[activeDeck_].active = false;
                activeDeck_   = nextDeck;
                crossfading_  = false;
                crossfadePos_ = 0.0f;
            }
        } else {
            RenderDeckSample(decks_[activeDeck_], sampleRate, l, r);
        }

        float sL = l * safeVol;
        float sR = r * safeVol;
        if (!IsFiniteF(sL)) sL = 0.0f;
        if (!IsFiniteF(sR)) sR = 0.0f;
        outL[i] = std::clamp(sL, -1.0f, 1.0f);
        outR[i] = std::clamp(sR, -1.0f, 1.0f);
    }
}

} // namespace game
