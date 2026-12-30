#include "audio.h"
#include "loading.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace game {

namespace {
constexpr int kSampleRate = 44100;
constexpr int kStreamBufFrames = 2048;
constexpr int kStreamChannels = 2;
constexpr double kInvSampleRate = 1.0 / static_cast<double>(kSampleRate);

// 2048-entry sine LUT + fast rational tanh for the real-time engine and mix DSP
constexpr int kAudioSinLutSize = 2048;
constexpr int kAudioSinLutMask = kAudioSinLutSize - 1;

struct AudioSinLut {
    float data[kAudioSinLutSize + 1]{};
    AudioSinLut() {
        for (int i = 0; i <= kAudioSinLutSize; ++i) {
            data[i] = static_cast<float>(std::sin((static_cast<double>(i) / static_cast<double>(kAudioSinLutSize)) * 2.0 * PI));
        }
    }
};

inline float FastSinTurnsA(double turns) {
    static const AudioSinLut lut{};
    double scaled = turns * static_cast<double>(kAudioSinLutSize);
    int idx = static_cast<int>(std::floor(scaled));
    float frac = static_cast<float>(scaled - static_cast<double>(idx));
    int i0 = idx & kAudioSinLutMask;
    return lut.data[i0] + (lut.data[i0 + 1] - lut.data[i0]) * frac;
}

inline float FastTanhA(float x) {
    if (x < -3.0f) return -1.0f;
    if (x >  3.0f) return  1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float PolyBlep(double t, double dt) {
    if (t < dt) {
        double x = t / dt;
        return static_cast<float>(x + x - x * x - 1.0);
    } else if (t > 1.0 - dt) {
        double x = (t - 1.0) / dt;
        return static_cast<float>(x * x + x + x + 1.0);
    }
    return 0.0f;
}
// Engine character of each archetype: Interceptor high-pitched, Muscle V8, Juggernaut heavy diesel
struct EngineProfile {
    float  baseHz, spanHz;                    // Fundamental at idle and range up to the red line
    double h2, h3, h4;                        // Oscillator ratios
    float  fund, saw, second, sub, third;     // Harmonic mix
    float  burble;                            // Exhaust crackle off throttle
};

const EngineProfile kEngines[kDmArchetypeCount] = {
    { 56.0f, 160.0f, 2.0, 0.5,  3.0, 0.34f, 0.26f, 0.24f, 0.22f, 0.10f, 0.11f },
    { 38.0f, 102.0f, 1.5, 0.5,  2.0, 0.30f, 0.24f, 0.16f, 0.42f, 0.06f, 0.20f },
    { 28.0f,  74.0f, 1.5, 0.75, 2.5, 0.30f, 0.32f, 0.18f, 0.40f, 0.12f, 0.14f }
};

const EngineProfile& GetEngine(DmArchetype a) {
    return kEngines[std::clamp(static_cast<int>(a), 0, kDmArchetypeCount - 1)];
}

constexpr int kGearCount = 5;

// 0..1 engine revs for a speed fraction, climbing again after each gear change
float RevsInGear(float speedNorm, int gear) {
    const float width = 1.0f / static_cast<float>(kGearCount);
    const float inGear = (speedNorm - width * static_cast<float>(gear)) / width;
    return std::clamp((gear == 0 ? 0.05f : 0.42f) + (gear == 0 ? 0.90f : 0.53f) * inGear, 0.0f, 1.0f);
}
} // namespace

Sound AudioSystem::BuildToneSfx(float freqStart, float freqEnd, float duration,
                                float amp, bool chord, bool noise) {
    int count = static_cast<int>(kSampleRate * duration);
    std::vector<int16_t> samples(count, 0);
    double phase = 0.0, phase2 = 0.0, phase3 = 0.0;
    uint32_t rng = 0xCAFEBABEu;

    for (int i = 0; i < count; ++i) {
        float t = static_cast<float>(i) / std::max(1, count - 1);
        float env = std::sin(std::min(1.0f, t * 25.0f) * PI * 0.5f) * std::pow(1.0f - t, 1.35f);
        float freq = freqStart + (freqEnd - freqStart) * t;

        phase  += (2.0 * PI * freq) / kSampleRate;
        phase2 += (2.0 * PI * freq * 1.2599) / kSampleRate; // Major third
        phase3 += (2.0 * PI * freq * 1.4983) / kSampleRate; // Perfect fifth

        float s = 0.0f;
        if (noise) {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            float n = (static_cast<float>(rng & 0xFFFFu) / 32768.0f) - 1.0f;
            // Combine low thud + metallic crunch
            s = n * 0.65f + std::sin(static_cast<float>(phase)) * 0.55f;
        } else if (chord) {
            s = (std::sin(static_cast<float>(phase)) +
                 0.7f * std::sin(static_cast<float>(phase2)) +
                 0.6f * std::sin(static_cast<float>(phase3))) * 0.45f;
        } else {
            // Punchy retro arcade tone (fundamental + mild square harmonic)
            float f1 = std::sin(static_cast<float>(phase));
            float f2 = std::sin(static_cast<float>(phase * 2.0));
            s = f1 * 0.72f + f2 * 0.28f;
        }

        float val = std::clamp(s * env * amp, -1.0f, 1.0f);
        samples[i] = static_cast<int16_t>(val * 32000.0f);
    }

    Wave w{};
    w.frameCount = static_cast<unsigned int>(count);
    w.sampleRate = kSampleRate;
    w.sampleSize = 16;
    w.channels   = 1;
    w.data       = samples.data();

    Sound snd = LoadSoundFromWave(w);
    return snd;
}

Sound AudioSystem::BuildArpeggioSfx(const float* freqs, int count, float stepDur, float amp) {
    int stepFrames = static_cast<int>(kSampleRate * stepDur);
    int totalFrames = stepFrames * count;
    std::vector<int16_t> samples(totalFrames, 0);

    for (int n = 0; n < count; ++n) {
        double phase = 0.0;
        for (int i = 0; i < stepFrames; ++i) {
            float t = static_cast<float>(i) / std::max(1, stepFrames - 1);
            float env = std::sin(std::min(1.0f, t * 20.0f) * PI * 0.5f) * (1.0f - t * 0.65f);
            phase += (2.0 * PI * freqs[n]) / kSampleRate;
            float s = std::sin(static_cast<float>(phase)) * 0.75f +
                      std::sin(static_cast<float>(phase * 2.0)) * 0.25f;
            float val = std::clamp(s * env * amp, -1.0f, 1.0f);
            samples[n * stepFrames + i] = static_cast<int16_t>(val * 32000.0f);
        }
    }

    Wave w{};
    w.frameCount = static_cast<unsigned int>(totalFrames);
    w.sampleRate = kSampleRate;
    w.sampleSize = 16;
    w.channels   = 1;
    w.data       = samples.data();
    return LoadSoundFromWave(w);
}

Sound AudioSystem::BuildFilteredNoiseSfx(float duration, float cutoffStart, float cutoffEnd, float amp, bool rumble) {
    int count = static_cast<int>(kSampleRate * duration);
    std::vector<int16_t> samples(static_cast<size_t>(count), 0);
    uint32_t rng = rumble ? 0xA1B2C3D4u : 0xD4C3B2A1u;
    float lp1 = 0.0f, lp2 = 0.0f;
    double ph = 0.0;
    for (int i = 0; i < count; ++i) {
        float t = static_cast<float>(i) / std::max(1, count - 1);
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        float n = (static_cast<float>(rng & 0xFFFFu) / 32768.0f) - 1.0f;
        float fc = cutoffStart + (cutoffEnd - cutoffStart) * t;
        float a = std::clamp((2.0f * PI * fc) / static_cast<float>(kSampleRate), 0.001f, 0.85f);
        lp1 += a * (n - lp1);
        lp2 += a * (lp1 - lp2);
        float env = std::sin(std::min(1.0f, t * 9.0f) * PI * 0.5f) * std::pow(1.0f - t, rumble ? 1.15f : 1.55f);
        float s = lp2 * 2.2f;
        if (rumble) {
            ph += (2.0 * PI * (56.0f - 22.0f * t)) / kSampleRate;
            float crack = (t < 0.14f) ? (n * (1.0f - t / 0.14f) * 0.45f) : 0.0f;
            s = (lp2 * 3.1f + std::sin(static_cast<float>(ph)) * 0.25f + crack);
        }
        samples[i] = static_cast<int16_t>(std::clamp(s * env * amp, -1.0f, 1.0f) * 32000.0f);
    }
    Wave w{};
    w.frameCount = static_cast<unsigned int>(count);
    w.sampleRate = kSampleRate;
    w.sampleSize = 16;
    w.channels   = 1;
    w.data       = samples.data();
    return LoadSoundFromWave(w);
}

// One-shot sound described by a function of the time (s) and of a white noise sample
Sound AudioSystem::BuildSfx(float seconds, const std::function<float(float t, float noise)>& wave, float loudness) {
    const int count = static_cast<int>(kSampleRate * seconds);
    std::vector<int16_t> samples(static_cast<size_t>(count), 0);
    uint32_t rng = 0x9E3779B9u ^ static_cast<uint32_t>(count * 31 + ++shotCount_ * 7919);
    for (int i = 0; i < count; ++i) {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        const float n = static_cast<float>(rng & 0xFFFFu) / 32768.0f - 1.0f, t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float tail = std::min(1.0f, (seconds - t) * 80.0f); // Never a click at the end
        samples[static_cast<size_t>(i)] = static_cast<int16_t>(std::tanh(wave(t, n)) * tail * 31000.0f);
    }
    if (loudness > 0.0f && count > 0) {
        double sum = 0.0; int peak = 1;
        for (int16_t s : samples) { sum += static_cast<double>(s) * s; peak = std::max(peak, std::abs(static_cast<int>(s))); }
        const float rms = std::max(1.0f, static_cast<float>(std::sqrt(sum / count)));
        const float gain = std::min(loudness * 32767.0f / rms, 30500.0f / static_cast<float>(peak));
        for (int16_t& s : samples) s = static_cast<int16_t>(static_cast<float>(s) * gain);
    }
    Wave w{};
    w.frameCount = static_cast<unsigned int>(count);
    w.sampleRate = kSampleRate; w.sampleSize = 16; w.channels = 1;
    w.data       = samples.data();
    return LoadSoundFromWave(w);
}

void AudioSystem::ForEachCitySfx(const std::function<void(Sound&)>& f) {
    for (auto& s : sfxGatling_)    f(s);
    for (auto& s : sfxGatlingFar_) f(s);
    for (auto& s : sfxCase_)       f(s);
    for (auto& s : sfxFear_)       f(s);
    for (auto& s : sfxPain_)       f(s);
    for (auto& s : sfxPedHit_)     f(s);
    f(sfxNearMiss_); f(sfxNitro_); f(sfxBallDrop_); f(sfxBallHit_); f(sfxHorn_);
}

// ---- Voices of the passers-by. A glottal wave goes through the four resonances of a throat; the vowel, the pitch
// and the strength follow a few points in time: that is enough for "aaah", "oh !", "non !", "aie !"...
namespace {
struct Vowel { float f1, f2, f3, f4; };
constexpr Vowel kA{ 780, 1300, 2500, 3400 }, kE{ 420, 2050, 2650, 3500 }, kI{ 300, 2250, 3000, 3600 }, kO{ 430, 860, 2450, 3300 }, kU{ 320, 760, 2250, 3200 }, kEu{ 560, 1450, 2450, 3400 }, kN{ 260, 1150, 2200, 3100 };
struct CryPoint { float t; Vowel v; float pitch, gain, breath; }; // t: 0..1 of the cry, pitch: times the pitch of the voice
struct Cry { float seconds; std::vector<CryPoint> p; float vibrato, rough; };

const std::vector<Cry>& FearCries() {
    static const std::vector<Cry> c = {
        { 0.95f, { { 0.00f, kEu, 0.80f, 0.0f, 0.5f }, { 0.06f, kA, 1.15f, 1.0f, 0.1f }, { 0.30f, kA, 1.55f, 1.0f, 0.1f }, { 0.72f, kA, 1.42f, 0.8f, 0.2f }, { 1.00f, kEu, 1.00f, 0.0f, 0.6f } }, 0.030f, 0.25f }, // Aaaah !
        { 0.34f, { { 0.00f, kO, 1.00f, 0.0f, 0.6f }, { 0.10f, kO, 1.32f, 1.0f, 0.1f }, { 0.50f, kO, 1.12f, 0.9f, 0.1f }, { 1.00f, kU, 0.78f, 0.0f, 0.4f } }, 0.010f, 0.08f },                                  // Oh !
        { 0.62f, { { 0.00f, kN, 1.00f, 0.0f, 0.0f }, { 0.10f, kN, 1.05f, 0.55f, 0.0f }, { 0.22f, kO, 1.42f, 1.0f, 0.1f }, { 0.66f, kO, 1.30f, 0.9f, 0.1f }, { 0.84f, kN, 1.02f, 0.5f, 0.0f }, { 1.00f, kN, 0.85f, 0.0f, 0.0f } }, 0.018f, 0.18f }, // Non !
        { 0.86f, { { 0.00f, kU, 0.85f, 0.0f, 0.4f }, { 0.12f, kU, 1.00f, 0.8f, 0.1f }, { 0.30f, kA, 1.48f, 1.0f, 0.1f }, { 0.58f, kA, 1.30f, 1.0f, 0.1f }, { 1.00f, kO, 0.72f, 0.0f, 0.4f } }, 0.022f, 0.30f }, // Ouaaah !
        { 1.10f, { { 0.00f, kI, 1.20f, 0.0f, 0.4f }, { 0.05f, kI, 1.70f, 0.9f, 0.1f }, { 0.35f, kE, 1.95f, 1.0f, 0.1f }, { 0.75f, kI, 1.86f, 0.8f, 0.2f }, { 1.00f, kI, 1.40f, 0.0f, 0.6f } }, 0.042f, 0.12f }  // Iiiih !
    };
    return c;
}
const std::vector<Cry>& PainCries() {
    static const std::vector<Cry> c = {
        { 0.52f, { { 0.00f, kA, 1.20f, 0.0f, 0.2f }, { 0.07f, kA, 1.62f, 1.0f, 0.1f }, { 0.42f, kA, 1.48f, 1.0f, 0.1f }, { 0.70f, kI, 1.30f, 0.8f, 0.1f }, { 1.00f, kE, 0.90f, 0.0f, 0.4f } }, 0.012f, 0.30f }, // Aie !
        { 0.30f, { { 0.00f, kU, 1.00f, 0.0f, 0.8f }, { 0.12f, kEu, 1.10f, 1.0f, 0.5f }, { 0.45f, kU, 0.80f, 0.7f, 0.6f }, { 1.00f, kU, 0.58f, 0.0f, 1.0f } }, 0.000f, 0.45f },                                 // Ouf !
        { 0.74f, { { 0.00f, kA, 1.35f, 0.0f, 0.2f }, { 0.05f, kA, 1.85f, 1.0f, 0.1f }, { 0.30f, kEu, 1.55f, 0.9f, 0.1f }, { 1.00f, kO, 0.70f, 0.0f, 0.5f } }, 0.035f, 0.40f }                                  // Cry that flies away
    };
    return c;
}
struct Throat { float hz, size, breath; }; // size: longer throat = lower resonances
constexpr Throat kThroats[6] = { { 128.0f, 1.00f, 0.05f }, { 232.0f, 1.17f, 0.09f }, { 104.0f, 0.93f, 0.10f }, { 268.0f, 1.21f, 0.05f }, { 335.0f, 1.36f, 0.07f }, { 158.0f, 1.05f, 0.16f } };
} // namespace

void AudioSystem::BuildVoices() {
    auto speak = [&](const Throat& th, const Cry& cry, float bend) {
        struct State { float ph = 0.0f, drift = 0.0f, low[4]{}, band[4]{}, tilt = 0.0f, prev = 0.0f; };
        auto st = std::make_shared<State>();
        const float len = cry.seconds * (0.92f + 0.16f * bend);
        return BuildSfx(len, [=](float t, float n) {
            State& s = *st;
            const float u = t / len;
            size_t k = 0;
            while (k + 2 < cry.p.size() && u > cry.p[k + 1].t) ++k;
            const CryPoint &a = cry.p[k], &b = cry.p[k + 1];
            float x = std::clamp((u - a.t) / std::max(0.001f, b.t - a.t), 0.0f, 1.0f);
            const float e = x * x * (3.0f - 2.0f * x);
            auto mix = [&](float p, float q) { return p + (q - p) * e; };
            s.drift += 0.0022f * (n - s.drift);
            const float hz = th.hz * mix(a.pitch, b.pitch) * (1.0f + 0.05f * (bend - 0.5f)) * (1.0f + cry.vibrato * std::sin(2.0f * PI * (5.6f + bend) * t) + 0.55f * s.drift);
            s.ph += hz / static_cast<float>(kSampleRate);
            if (s.ph >= 1.0f) s.ph -= 1.0f;
            // Opens slowly, snaps shut: this is what makes it a voice and not a horn
            const float open = 0.62f, flow = s.ph < open ? 0.5f - 0.5f * std::cos(PI * s.ph / open * 1.55f) : 0.0f;
            const float rough = 1.0f - cry.rough * (0.5f + 0.5f * std::sin(2.0f * PI * hz * 0.5f * t)) * mix(a.gain, b.gain);
            const float buzz = (flow - s.prev) * static_cast<float>(kSampleRate) / hz * 0.085f * rough;
            s.prev = flow;
            const float air = th.breath + mix(a.breath, b.breath) * 0.45f, in = buzz * (1.0f - 0.4f * air) + n * air * 0.35f;
            const float f[4] = { mix(a.v.f1, b.v.f1), mix(a.v.f2, b.v.f2), mix(a.v.f3, b.v.f3), mix(a.v.f4, b.v.f4) };
            constexpr float width[4] = { 95.0f, 120.0f, 180.0f, 260.0f }, level[4] = { 1.0f, 0.62f, 0.34f, 0.16f };
            float out = 0.0f;
            for (int q = 0; q < 4; ++q) {
                const float fq = std::max(f[q] * th.size, q == 0 ? hz * 1.02f : 0.0f); // A shout opens the mouth: the first resonance follows the pitch
                const float c = 2.0f * std::sin(PI * std::min(fq, 6000.0f) / static_cast<float>(kSampleRate)), damp = width[q] / fq;
                s.band[q] += c * (in - s.low[q] - damp * s.band[q]);
                s.low[q]  += c * s.band[q];
                out += level[q] * damp * 3.2f * s.band[q];
            }
            return out * mix(a.gain, b.gain) * 0.95f;
        }, 0.17f);
    };
    for (int v = 0; v < kVoices; ++v) {
        for (int c = 0; c < kFearCries; ++c) sfxFear_[static_cast<size_t>(v * kFearCries + c)] = speak(kThroats[v], FearCries()[static_cast<size_t>(c)], static_cast<float>((v * 7 + c * 3) % 10) * 0.1f);
        for (int c = 0; c < kPainCries; ++c) sfxPain_[static_cast<size_t>(v * kPainCries + c)] = speak(kThroats[v], PainCries()[static_cast<size_t>(c)], static_cast<float>((v * 3 + c * 7) % 10) * 0.1f);
    }
}

void AudioSystem::PlayCry(const DmAudioEvents& ev, const Camera3D& ear) {
    if (!sfxReady_) return;
    const bool hit = ev.pedHit;
    const int  voice = ((ev.pedVoice * 7 + 3) % kVoices + kVoices) % kVoices, count = hit ? kPainCries : kFearCries;
    int pick = 0;
    for (int tries = 0; tries < 8; ++tries) {
        pick = voice * count + GetRandomValue(0, count - 1);
        const int id = pick + (hit ? 1000 : 0);
        if (std::find(lastCries_.begin(), lastCries_.end(), id) == lastCries_.end()) break;
    }
    lastCries_[static_cast<size_t>(cryCount_++ % static_cast<int>(lastCries_.size()))] = pick + (hit ? 1000 : 0);
    Sound& snd = hit ? sfxPain_[static_cast<size_t>(pick)] : sfxFear_[static_cast<size_t>(pick)];
    // From where the person stands
    const Vector3 f = Vector3Normalize(Vector3Subtract(ear.target, ear.position)), r = Vector3Normalize(Vector3CrossProduct(f, Vector3{ 0, 1, 0 }));
    const Vector3 to = Vector3Subtract(ev.pedPos, ear.position);
    const float   side = Vector3DotProduct(to, r) / std::max(4.0f, Vector3Length(to));
    const float   closeness = 1.0f / (1.0f + std::max(0.0f, ev.pedDist - 6.0f) * 0.055f);
    SetSoundPan(snd, std::clamp(0.5f - 0.36f * side, 0.0f, 1.0f)); // raylib: 1 = left
    PlaySfx(snd, (hit ? 0.72f : 0.50f) * closeness, 1.0f + 0.01f * static_cast<float>(GetRandomValue(-6, 6)));
}

void AudioSystem::BuildCitySfx() {
    auto tone = [](float hz, float t) { return std::sin(2.0f * PI * hz * t); };
    // Heavy cannon: crack of the powder, low thump, steel receiver ringing, then the echo of the street
    for (int v = 0; v < kGatlingVariants; ++v) {
        const float k = 0.93f + 0.028f * static_cast<float>(v);
        auto lp = std::make_shared<std::array<float, 3>>();
        sfxGatling_[static_cast<size_t>(v)] = BuildSfx(0.34f, [=](float t, float n) {
            float& low = (*lp)[0]; float& mid = (*lp)[1]; float& far = (*lp)[2];
            low += 0.05f * (n - low); mid += 0.30f * (n - mid); far += 0.09f * (n - far);
            const float crack = (n * 0.7f + mid) * std::exp(-t * 210.0f) * 1.5f;
            const float body  = mid * std::exp(-t * 48.0f) * 1.5f;
            const float thump = std::sin(2.0f * PI * k * (62.0f * t + 2.3f * (1.0f - std::exp(-t * 42.0f)))) * std::exp(-t * 26.0f) * 1.35f;
            const float steel = (tone(1130.0f * k, t) + 0.7f * tone(1873.0f * k, t) + 0.5f * tone(2941.0f * k, t)) * std::exp(-t * 62.0f) * 0.20f;
            const float bolt  = t > 0.026f ? (n * 0.5f + tone(3300.0f * k, t)) * std::exp(-(t - 0.026f) * 320.0f) * 0.22f : 0.0f;
            const float e1 = t > 0.095f ? far * std::exp(-(t - 0.095f) * 24.0f) * 0.9f : 0.0f, e2 = t > 0.170f ? far * std::exp(-(t - 0.170f) * 17.0f) * 0.5f : 0.0f;
            return crack + body + thump + low * std::exp(-t * 20.0f) * 2.2f + steel + bolt + e1 + e2;
        });
    }
    for (int v = 0; v < kGatlingFar; ++v) { // Heard across the streets: no more crack, a dull knock
        const float k = 0.90f + 0.05f * static_cast<float>(v);
        auto lp = std::make_shared<std::array<float, 2>>();
        sfxGatlingFar_[static_cast<size_t>(v)] = BuildSfx(0.40f, [=](float t, float n) {
            (*lp)[0] += 0.11f * (n - (*lp)[0]); (*lp)[1] += 0.11f * ((*lp)[0] - (*lp)[1]);
            const float rise = std::min(1.0f, t * 260.0f);
            return rise * ((*lp)[1] * std::exp(-t * 15.0f) * 3.6f + std::sin(2.0f * PI * k * (58.0f * t + 1.5f * (1.0f - std::exp(-t * 36.0f)))) * std::exp(-t * 24.0f) * 0.9f);
        });
    }
    for (int v = 0; v < 3; ++v) { // Brass cases on the asphalt
        const float k = 1.0f + 0.13f * static_cast<float>(v);
        sfxCase_[static_cast<size_t>(v)] = BuildSfx(0.26f, [=](float t, float) {
            float s = 0.0f;
            for (float at : { 0.0f, 0.085f, 0.140f }) if (t > at) s += (tone(4120.0f * k, t - at) + 0.6f * tone(6230.0f * k, t - at)) * std::exp(-(t - at) * 58.0f) * 0.3f;
            return s;
        });
    }
    BuildVoices();
    for (int v = 0; v < 2; ++v) { // Comic thud
        const float k = 1.0f + 0.22f * static_cast<float>(v);
        auto lp = std::make_shared<float>(0.0f);
        sfxPedHit_[static_cast<size_t>(v)] = BuildSfx(0.24f, [=](float t, float n) {
            *lp += 0.16f * (n - *lp);
            return std::sin(2.0f * PI * k * (70.0f * t + 1.9f * (1.0f - std::exp(-t * 28.0f)))) * std::exp(-t * 19.0f) * 1.2f + *lp * std::exp(-t * 34.0f) * 1.6f;
        });
    }
    {
        auto lp = std::make_shared<std::array<float, 2>>();
        sfxNearMiss_ = BuildSfx(0.36f, [=](float t, float n) { // Air pushed aside
            const float u = t / 0.36f, a = 0.05f + 0.22f * std::sin(PI * u);
            (*lp)[0] += a * (n - (*lp)[0]); (*lp)[1] += 0.03f * ((*lp)[0] - (*lp)[1]);
            return ((*lp)[0] - (*lp)[1]) * std::sin(PI * u) * 1.5f;
        });
        auto l2 = std::make_shared<float>(0.0f);
        sfxNitro_ = BuildSfx(0.55f, [=](float t, float n) { // Ignition of the jet
            *l2 += (0.04f + 0.30f * std::min(1.0f, t * 5.0f)) * (n - *l2);
            return *l2 * std::min(1.0f, t * 60.0f) * std::exp(-t * 4.5f) * 1.6f + std::sin(2.0f * PI * (60.0f * t + 90.0f * t * t)) * std::exp(-t * 7.0f) * 0.7f;
        });
    }
    sfxBallDrop_ = BuildSfx(0.70f, [=](float t, float n) { // Cable that snaps
        return n * std::exp(-t * 90.0f) * 1.2f + (tone(620.0f, t * (1.0f + 0.5f * t)) + 0.6f * tone(1490.0f, t) + 0.4f * tone(2210.0f, t)) * std::exp(-t * 6.5f) * 0.35f;
    });
    {
        auto lp = std::make_shared<float>(0.0f);
        sfxBallHit_ = BuildSfx(0.95f, [=](float t, float n) { // Tons of steel on the street
            *lp += 0.06f * (n - *lp);
            return std::sin(2.0f * PI * (38.0f * t + 2.6f * (1.0f - std::exp(-t * 20.0f)))) * std::exp(-t * 6.0f) * 1.4f + *lp * std::exp(-t * 5.0f) * 3.0f + tone(410.0f, t) * std::exp(-t * 13.0f) * 0.30f;
        });
    }
    sfxHorn_ = BuildSfx(1.15f, [=](float t, float) { // Air horn of the tanker: two long calls
        const bool on = t < 0.38f || t > 0.50f;
        float s = 0.0f;
        for (float hz : { 233.0f, 277.0f, 349.0f }) { const float x = std::fmod(t * hz, 1.0f); s += (x * 2.0f - 1.0f) * 0.20f + tone(hz, t) * 0.16f; }
        const float local = t < 0.44f ? t : t - 0.50f;
        return on ? s * std::min(1.0f, std::max(0.0f, local) * 30.0f) * std::min(1.0f, std::fabs((t < 0.44f ? 0.38f : 1.15f) - t) * 22.0f) : 0.0f;
    });
}

void AudioSystem::Init() {
    InitAudioDevice();
    ready_ = IsAudioDeviceReady();
    if (!ready_) return;

    SetAudioStreamBufferSizeDefault(kStreamBufFrames);
    synthStream_ = LoadAudioStream(kSampleRate, 16, kStreamChannels);
    PlayAudioStream(synthStream_);

    sfxMenuClick_   = BuildToneSfx(620.0f, 680.0f, 0.045f, 0.32f);
    sfxMenuConfirm_ = BuildToneSfx(523.25f, 783.99f, 0.14f, 0.45f, true);

    // The rest takes a few tenths of a second: computed behind the first menu
    builder_ = std::thread([this] { bg::Enter(); BuildCombatSfx(); sfxReady_ = true; });
}

void AudioSystem::BuildCombatSfx() {
    // Deathmatch Cyberpunk combat SFX (100% procedural!)
    BuildCitySfx();
    sfxDmBulletHit_ = BuildToneSfx(2350.0f, 720.0f, 0.085f, 0.55f, false, true); // Metallic ricochet
    sfxDmRocket_    = BuildFilteredNoiseSfx(0.32f, 1400.0f, 420.0f, 0.45f, false);
    sfxDmLockOn_    = BuildToneSfx(1680.0f, 1820.0f, 0.055f, 0.25f, false, false);
    sfxDmMissile_   = BuildFilteredNoiseSfx(0.42f, 1800.0f, 540.0f, 0.52f, false);
    sfxWarnLock_    = BuildSfx(0.085f, [](float t, float) { const float x = std::sin(2.0f * PI * 1240.0f * t); return (x + 0.35f * x * x * x) * 0.55f * std::min(1.0f, t * 700.0f); });
    sfxWarnMissile_ = BuildSfx(0.150f, [](float t, float) {
        const float hz = t < 0.075f ? 1480.0f : 1110.0f, x = std::fmod(t * hz, 1.0f);
        return ((x < 0.5f ? 0.55f : -0.55f) + 0.45f * std::sin(2.0f * PI * hz * 1.5f * t)) * 0.62f * std::min(1.0f, t * 600.0f);
    });
    sfxDmFlares_    = BuildFilteredNoiseSfx(0.38f, 2600.0f, 900.0f, 0.40f, false);
    sfxDmMine_      = BuildToneSfx(520.0f, 340.0f, 0.14f, 0.42f, false, false);
    sfxDmExplosion_ = BuildFilteredNoiseSfx(0.68f, 650.0f, 95.0f, 0.78f, true);
    sfxDmChain_     = BuildFilteredNoiseSfx(0.82f, 920.0f, 110.0f, 0.85f, true);
    sfxDmCollapse_  = BuildFilteredNoiseSfx(1.65f, 320.0f, 65.0f, 0.88f, true);
    sfxDmTremble_   = BuildFilteredNoiseSfx(2.20f, 150.0f, 90.0f, 0.70f, true);
    sfxDmEmp_       = BuildToneSfx(1280.0f, 110.0f, 0.55f, 0.65f, true, true);
    sfxDmNitroRam_  = BuildToneSfx(220.0f, 880.0f, 0.48f, 0.62f, true, true);
    sfxDmBlackout_  = BuildToneSfx(440.0f, 52.0f, 0.95f, 0.65f, false, true);
    const float orbNotes[3] = { 523.25f, 659.25f, 1046.5f };
    sfxDmOrbital_   = BuildArpeggioSfx(orbNotes, 3, 0.10f, 0.60f);
    const float pkNotes[2]  = { 659.25f, 987.77f };
    sfxDmPickup_    = BuildArpeggioSfx(pkNotes, 2, 0.055f, 0.45f);
    const float klNotes[3]  = { 783.99f, 1174.66f, 1567.98f };
    sfxDmKill_      = BuildArpeggioSfx(klNotes, 3, 0.05f, 0.58f);
}

void AudioSystem::Shutdown() {
    if (builder_.joinable()) builder_.join();
    musicEngine_.Reset();
    if (!ready_) return;
    UnloadAudioStream(synthStream_);
    UnloadSound(sfxMenuClick_);
    UnloadSound(sfxMenuConfirm_);
    ForEachCitySfx([](Sound& s) { UnloadSound(s); });
    UnloadSound(sfxDmBulletHit_);
    UnloadSound(sfxDmRocket_);
    UnloadSound(sfxDmLockOn_);
    UnloadSound(sfxDmMissile_);
    UnloadSound(sfxWarnLock_);
    UnloadSound(sfxWarnMissile_);
    UnloadSound(sfxDmFlares_);
    UnloadSound(sfxDmMine_);
    UnloadSound(sfxDmExplosion_);
    UnloadSound(sfxDmChain_);
    UnloadSound(sfxDmCollapse_);
    UnloadSound(sfxDmTremble_);
    UnloadSound(sfxDmEmp_);
    UnloadSound(sfxDmNitroRam_);
    UnloadSound(sfxDmBlackout_);
    UnloadSound(sfxDmOrbital_);
    UnloadSound(sfxDmPickup_);
    UnloadSound(sfxDmKill_);
    CloseAudioDevice();
    ready_ = false;
}

void AudioSystem::PlaySfx(Sound& snd, float volume, float pitch) {
    if (!ready_ || lastSfxGain_ <= 0.001f || (!sfxReady_ && &snd != &sfxMenuClick_ && &snd != &sfxMenuConfirm_)) return;
    SetSoundVolume(snd, std::clamp(volume * lastSfxGain_, 0.0f, 1.0f));
    SetSoundPitch(snd, pitch);
    PlaySound(snd);
}

void AudioSystem::PlayMenuClick() {
    PlaySfx(sfxMenuClick_, 1.0f, 1.0f);
}

void AudioSystem::PlayMenuConfirm() {
    PlaySfx(sfxMenuConfirm_, 1.0f, 1.0f);
}

int AudioSystem::NextMusicTrack(const MusicContext& musicCtx, MusicMode mode) {
    return musicEngine_.NextTrack(musicCtx, mode);
}

void AudioSystem::SelectMusicTrack(int trackIndex, bool immediate) {
    musicEngine_.SelectTrack(trackIndex, immediate);
}

void AudioSystem::UpdateNearbyVoices(const DeathmatchWorld& dm, const Camera3D& listenerCam, bool enginesOn) {
    if (!enginesOn) {
        for (auto& v : aiVoices_) v.targetGain = 0.0f;
        return;
    }

    const auto& cars = dm.GetCars();
    const DmCar& player = dm.GetPlayer();
    Vector3 camPos = listenerCam.position;
    Vector3 camFwd = Vector3Normalize(Vector3Subtract(listenerCam.target, listenerCam.position));
    Vector3 camUp  = Vector3Normalize(listenerCam.up);
    // In our right-handed world (+Z forward, -X right), Cross(camFwd, camUp) points screen-right
    Vector3 camRight = Vector3Normalize(Vector3CrossProduct(camFwd, camUp));
    Vector3 listenerVel = player.vel;

    struct Candidate {
        int   carIdx;
        float dist;
    };
    Candidate nearList[kMaxAiVoices];
    int nearCount = 0;
    constexpr float kMaxHearDist = 72.0f;
    constexpr float kMaxHearDistSq = kMaxHearDist * kMaxHearDist;

    for (int i = 0; i < static_cast<int>(cars.size()); ++i) {
        if (cars[i].isPlayer || !cars[i].alive) continue;
        float dSq = Vector3DistanceSqr(cars[i].pos, camPos);
        if (dSq >= kMaxHearDistSq) continue;
        float d = std::sqrt(dSq);
        int insertAt = nearCount;
        if (nearCount < kMaxAiVoices) {
            nearList[nearCount++] = Candidate{ i, d };
        } else if (d < nearList[kMaxAiVoices - 1].dist) {
            nearList[kMaxAiVoices - 1] = Candidate{ i, d };
            insertAt = kMaxAiVoices - 1;
        } else {
            continue;
        }
        // Maintain ascending order (max 4 elements, zero heap allocation)
        while (insertAt > 0 && nearList[insertAt].dist < nearList[insertAt - 1].dist) {
            std::swap(nearList[insertAt], nearList[insertAt - 1]);
            --insertAt;
        }
    }

    bool slotMatched[kMaxAiVoices] = { false, false, false, false };
    bool candAssigned[kMaxAiVoices] = { false, false, false, false };

    // Keep existing voice slots bound to the same carId for glitch-free phase continuity
    for (int c = 0; c < nearCount; ++c) {
        int cid = cars[nearList[c].carIdx].id;
        for (int s = 0; s < kMaxAiVoices; ++s) {
            if (!slotMatched[s] && aiVoices_[s].carId == cid) {
                slotMatched[s]  = true;
                candAssigned[c] = true;
                break;
            }
        }
    }

    // Assign remaining new close cars into quietest/unmatched slots
    for (int c = 0; c < nearCount; ++c) {
        if (candAssigned[c]) continue;
        int bestSlot = -1;
        float lowestGain = 1e9f;
        for (int s = 0; s < kMaxAiVoices; ++s) {
            if (!slotMatched[s] && aiVoices_[s].smoothGain < lowestGain) {
                lowestGain = aiVoices_[s].smoothGain;
                bestSlot = s;
            }
        }
        if (bestSlot >= 0) {
            aiVoices_[bestSlot].carId = cars[nearList[c].carIdx].id;
            slotMatched[bestSlot] = true;
            candAssigned[c] = true;
        }
    }

    // Fade out unmatched slots
    for (int s = 0; s < kMaxAiVoices; ++s) {
        if (!slotMatched[s]) {
            aiVoices_[s].targetGain = 0.0f;
            if (aiVoices_[s].smoothGain < 0.002f) {
                aiVoices_[s].carId = -1;
            }
        }
    }

    // Update acoustic parameters (stereo pan + Doppler frequency + distance attenuation)
    for (int c = 0; c < nearCount; ++c) {
        const DmCar& car = cars[nearList[c].carIdx];
        int slot = -1;
        for (int s = 0; s < kMaxAiVoices; ++s) {
            if (aiVoices_[s].carId == car.id) { slot = s; break; }
        }
        if (slot < 0) continue;

        Vector3 relPos = Vector3Subtract(car.pos, camPos);
        float dist = std::max(1.5f, nearList[c].dist);
        Vector3 dir = Vector3Scale(relPos, 1.0f / dist);

        // Stereo panning (-1 = left, +1 = right)
        float pan = std::clamp(Vector3DotProduct(dir, camRight), -1.0f, 1.0f);

        // Doppler shift based on radial closing velocity (positive = approaching -> higher pitch)
        Vector3 relVel = Vector3Subtract(car.vel, listenerVel);
        float approachSpeed = -Vector3DotProduct(relVel, dir);
        constexpr float kEffSoundSpeed = 235.0f; // Slightly expressive arcade Doppler
        float doppler = std::clamp(kEffSoundSpeed / std::max(130.0f, kEffSoundSpeed - approachSpeed), 0.72f, 1.38f);

        // Smooth distance falloff with clean fade-out near kMaxHearDist
        float invSq = 1.0f / (1.0f + (dist / 13.5f) * (dist / 13.5f));
        float edgeFade = std::clamp((kMaxHearDist - dist) / 18.0f, 0.0f, 1.0f);
        float speedFactor = std::clamp(0.35f + std::fabs(car.forwardSpeed) / 45.0f, 0.35f, 1.0f);

        // Subtle per-car pitch character (+-4%) so pack engines sound organic, not phasing together
        const float detune  = 0.96f + static_cast<float>(car.id % 9) * 0.01f;
        const float speed01 = std::clamp(std::fabs(car.forwardSpeed) / kDM.archetypes[static_cast<int>(car.archetype)].topSpeed, 0.0f, 0.999f);
        const float revs    = RevsInGear(speed01, static_cast<int>(speed01 * static_cast<float>(kGearCount)));
        const EngineProfile& eng = GetEngine(car.archetype);

        auto& v = aiVoices_[slot];
        v.archetype  = car.archetype;
        v.targetFreq = std::clamp((eng.baseHz + revs * eng.spanHz) * detune * doppler, 24.0f, 440.0f);
        v.targetGain = std::clamp(invSq * edgeFade * speedFactor, 0.0f, 1.0f);
        v.targetPan  = pan;
    }
}

void AudioSystem::FillSynthBuffer(int16_t* dst, int frames, float sfxGain, float musicGain,
                                  bool enginesOn, DmArchetype archetype) {
    // Guard against NaN/Inf creeping into recursive IIR filter states
    if (!std::isfinite(engineLp1_) || !std::isfinite(engineLp2_) ||
        !std::isfinite(screechBp1_) || !std::isfinite(screechLp1_) ||
        !std::isfinite(screechBp2_) || !std::isfinite(screechLp2_) ||
        !std::isfinite(rainLpL_) || !std::isfinite(rainLpR_)) {
        engineLp1_ = engineLp2_ = 0.0f;
        screechBp1_ = screechLp1_ = screechBp2_ = screechLp2_ = 0.0f;
        windLpL_ = windLpR_ = rainLpL_ = rainLpR_ = 0.0f;
        wetHiL_ = wetLoL_ = wetHiR_ = wetLoR_ = 0.0f;
        pinkB0L_ = pinkB1L_ = pinkB2L_ = pinkB0R_ = pinkB1R_ = pinkB2R_ = 0.0f;
    }

    const bool hasMusic = (musicGain > 0.001f);
    const bool hasSfx   = (sfxGain > 0.001f) && (enginesOn || smoothRain_ >= 0.015f);

    if (!hasMusic && !hasSfx) {
        std::fill(dst, dst + frames * kStreamChannels, 0);
        return;
    }
    // Render procedural music into fixed static scratch buffers (zero heap allocation!)
    static float musBufL[kStreamBufFrames];
    static float musBufR[kStreamBufFrames];
    const int safeFrames = std::min(frames, kStreamBufFrames);
    if (hasMusic) {
        musicEngine_.RenderStereo(musBufL, musBufR, safeFrames, kSampleRate, musicGain);
    } else {
        std::fill(musBufL, musBufL + safeFrames, 0.0f);
        std::fill(musBufR, musBufR + safeFrames, 0.0f);
    }

    if (!enginesOn) {
        // Quiet rainfall and music in the menus and during a pause
        float menuRainVol = (sfxGain > 0.001f && smoothRain_ >= 0.015f)
            ? std::clamp(smoothRain_ * kWeather.rainAmbientGain * 0.42f * sfxGain, 0.0f, 0.12f)
            : 0.0f;
        for (int i = 0; i < safeFrames; ++i) {
            float rL = 0.0f, rR = 0.0f;
            if (menuRainVol > 0.0001f) {
                noiseState_ ^= noiseState_ << 13; noiseState_ ^= noiseState_ >> 17; noiseState_ ^= noiseState_ << 5;
                float wnL = (static_cast<float>(noiseState_ & 0xFFFFu) / 32768.0f) - 1.0f;
                noiseState_ ^= noiseState_ << 13; noiseState_ ^= noiseState_ >> 17; noiseState_ ^= noiseState_ << 5;
                float wnR = (static_cast<float>(noiseState_ & 0xFFFFu) / 32768.0f) - 1.0f;

                pinkB0L_ = 0.99765f * pinkB0L_ + wnL * 0.0990460f;
                pinkB1L_ = 0.96300f * pinkB1L_ + wnL * 0.2965164f;
                pinkB2L_ = 0.57000f * pinkB2L_ + wnL * 1.0526913f;
                float pinkL = (pinkB0L_ + pinkB1L_ + pinkB2L_ + wnL * 0.1848f) * 0.14f;

                pinkB0R_ = 0.99765f * pinkB0R_ + wnR * 0.0990460f;
                pinkB1R_ = 0.96300f * pinkB1R_ + wnR * 0.2965164f;
                pinkB2R_ = 0.57000f * pinkB2R_ + wnR * 1.0526913f;
                float pinkR = (pinkB0R_ + pinkB1R_ + pinkB2R_ + wnR * 0.1848f) * 0.14f;

                rainLpL_ += (pinkL - rainLpL_) * 0.20f;
                rainLpR_ += (pinkR - rainLpR_) * 0.20f;
                rL = rainLpL_ * menuRainVol;
                rR = rainLpR_ * menuRainVol;
            }

            float outL = std::clamp(FastTanhA(rL + musBufL[i]), -0.98f, 0.98f);
            float outR = std::clamp(FastTanhA(rR + musBufR[i]), -0.98f, 0.98f);
            dst[i * 2]     = static_cast<int16_t>(outL * 32000.0f);
            dst[i * 2 + 1] = static_cast<int16_t>(outR * 32000.0f);
        }
        return;
    }

    const EngineProfile& prof = GetEngine(archetype);
    const float  revs   = smoothRevs_;
    const double baseHz = prof.baseHz + revs * prof.spanHz;

    // Gently keep top-end volume balanced so full-throttle straights never tire the ears
    float highRpmTame = 1.0f - 0.14f * std::max(0.0f, revs - 0.72f) / 0.28f;
    float engineVol   = (0.19f + smoothThrot_ * 0.14f + revs * 0.04f) * highRpmTame;
    // Wet tires squeal slightly less and spray instead; tire layers are muted while airborne
    float wetSquealAtt = 1.0f - smoothWet_ * 0.46f;
    float tireVol     = std::clamp(smoothDrift_ * (0.22f + smoothSpeed_ * 0.65f) * 0.24f * wetSquealAtt, 0.0f, 0.24f) * smoothGround_;
    float windVol     = std::clamp(smoothSpeed_ * smoothSpeed_ * 0.13f, 0.0f, 0.13f);
    float rainVol     = std::clamp(smoothRain_ * kWeather.rainAmbientGain, 0.0f, 0.22f);
    float wetRollVol  = std::clamp(smoothWet_ * (0.12f + 0.88f * smoothSpeed_ + smoothDrift_ * 0.45f)
                                   * kWeather.wetTireRollGain, 0.0f, 0.26f) * smoothGround_;
    constexpr float aiMaster = 0.20f;

    // 2-pole warm low-pass cutoff (stays below ear-fatiguing upper-mid buzz!)
    float lpAlpha = std::clamp(0.055f + smoothThrot_ * 0.11f + revs * 0.085f, 0.05f, 0.24f);

    const double dt1 = baseHz * kInvSampleRate;
    const double dt2 = dt1 * prof.h2;
    const double dt3 = dt1 * prof.h3;
    const double dt4 = dt1 * prof.h4;

    for (int i = 0; i < safeFrames; ++i) {
        // Decay gear-shift ignition cut envelope
        shiftCutEnv_ *= 0.9990f;
        // Advance anti-aliased oscillators
        enginePhase1_ += dt1; if (enginePhase1_ >= 1.0) enginePhase1_ -= 1.0;
        enginePhase2_ += dt2; if (enginePhase2_ >= 1.0) enginePhase2_ -= 1.0;
        enginePhase3_ += dt3; if (enginePhase3_ >= 1.0) enginePhase3_ -= 1.0;
        enginePhase4_ += dt4; if (enginePhase4_ >= 1.0) enginePhase4_ -= 1.0;

        float saw1 = static_cast<float>(enginePhase1_ * 2.0 - 1.0) - PolyBlep(enginePhase1_, dt1);
        float fund = FastSinTurnsA(enginePhase1_);
        float h2   = FastSinTurnsA(enginePhase2_);
        float sub  = FastSinTurnsA(enginePhase3_);
        float h3   = FastSinTurnsA(enginePhase4_);

        float rawEng = fund * prof.fund + saw1 * prof.saw + h2 * prof.second + sub * prof.sub + h3 * prof.third;

        // White noise source (two decorrelated values for stereo width)
        noiseState_ ^= noiseState_ << 13; noiseState_ ^= noiseState_ >> 17; noiseState_ ^= noiseState_ << 5;
        float wnL = (static_cast<float>(noiseState_ & 0xFFFFu) / 32768.0f) - 1.0f;
        noiseState_ ^= noiseState_ << 13; noiseState_ ^= noiseState_ >> 17; noiseState_ ^= noiseState_ << 5;
        float wnR = (static_cast<float>(noiseState_ & 0xFFFFu) / 32768.0f) - 1.0f;

        // Off-throttle deceleration burble
        float decelBurble = 0.0f;
        if (smoothThrot_ < 0.30f && revs > 0.28f) decelBurble = wnL * prof.burble * std::max(0.0f, sub);

        // Saturate BEFORE the 2-pole low-pass filter so overdrive stays silky and warm
        float preFilt = FastTanhA((rawEng + decelBurble) * (1.15f + smoothThrot_ * 0.55f))
                      * (1.0f - shiftCutEnv_ * 0.52f);
        engineLp1_ += (preFilt - engineLp1_) * lpAlpha;
        engineLp2_ += (engineLp1_ - engineLp2_) * lpAlpha;
        float eng = engineLp2_;

        // Dual-resonator tire squeal (slightly warmer pitch so long drifts stay pleasant)
        float f1 = 0.135f + smoothDrift_ * 0.032f + smoothSpeed_ * 0.015f;
        float f2 = f1 * 1.24f;
        float q  = 0.20f;
        float hp1 = wnL - screechLp1_ - q * screechBp1_;
        screechBp1_ += f1 * hp1;
        screechLp1_ += f1 * screechBp1_;

        float hp2 = wnR - screechLp2_ - q * screechBp2_;
        screechBp2_ += f2 * hp2;
        screechLp2_ += f2 * screechBp2_;

        float screechL = std::clamp(screechBp1_ * 0.85f + screechBp2_ * 0.30f, -1.0f, 1.0f);
        float screechR = std::clamp(screechBp2_ * 0.85f + screechBp1_ * 0.30f, -1.0f, 1.0f);

        // Stereo wind rush
        windLpL_ += (wnL - windLpL_) * 0.034f;
        windLpR_ += (wnR - windLpR_) * 0.034f;

        // Procedural stereo pink noise for rain ambience and wet tire spray
        float rainL = 0.0f, rainR = 0.0f;
        float wetL  = 0.0f, wetR  = 0.0f;
        if (rainVol > 0.0005f || wetRollVol > 0.0005f) {
            pinkB0L_ = 0.99765f * pinkB0L_ + wnL * 0.0990460f;
            pinkB1L_ = 0.96300f * pinkB1L_ + wnL * 0.2965164f;
            pinkB2L_ = 0.57000f * pinkB2L_ + wnL * 1.0526913f;
            float pinkL = (pinkB0L_ + pinkB1L_ + pinkB2L_ + wnL * 0.1848f) * 0.14f;

            pinkB0R_ = 0.99765f * pinkB0R_ + wnR * 0.0990460f;
            pinkB1R_ = 0.96300f * pinkB1R_ + wnR * 0.2965164f;
            pinkB2R_ = 0.57000f * pinkB2R_ + wnR * 1.0526913f;
            float pinkR = (pinkB0R_ + pinkB1R_ + pinkB2R_ + wnR * 0.1848f) * 0.14f;

            // Gentle low-passed pink rain patter
            rainLpL_ += (pinkL - rainLpL_) * 0.22f;
            rainLpR_ += (pinkR - rainLpR_) * 0.22f;
            rainL = rainLpL_;
            rainR = rainLpR_;

            // Band-passed wet tire spray hiss (mid-high sizzle rising smoothly with speed)
            float hiCut = 0.26f + smoothSpeed_ * 0.18f;
            wetHiL_ += (pinkL - wetHiL_) * hiCut;
            wetLoL_ += (pinkL - wetLoL_) * 0.055f;
            wetHiR_ += (pinkR - wetHiR_) * hiCut;
            wetLoR_ += (pinkR - wetLoR_) * 0.055f;
            wetL = (wetHiL_ - wetLoL_) * 1.65f;
            wetR = (wetHiR_ - wetLoR_) * 1.65f;
        }

        // Nearby enemy engines with smooth stereo pan & Doppler pitch
        float aiL = 0.0f;
        float aiR = 0.0f;
        for (int s = 0; s < kMaxAiVoices; ++s) {
            auto& v = aiVoices_[s];
            v.smoothGain += (v.targetGain - v.smoothGain) * 0.0018f;
            if (v.smoothGain < 0.0015f) continue;

            v.smoothFreq += (v.targetFreq - v.smoothFreq) * 0.0022f;
            v.smoothPan  += (v.targetPan  - v.smoothPan)  * 0.0025f;

            double hMult = GetEngine(v.archetype).h2;
            double adt1 = v.smoothFreq * kInvSampleRate;
            double adt2 = adt1 * hMult;
            v.phase1 += adt1; if (v.phase1 >= 1.0) v.phase1 -= 1.0;
            v.phase2 += adt2; if (v.phase2 >= 1.0) v.phase2 -= 1.0;

            float aSaw = static_cast<float>(v.phase1 * 2.0 - 1.0) - PolyBlep(v.phase1, adt1);
            float aSin = FastSinTurnsA(v.phase1);
            float aH2  = FastSinTurnsA(v.phase2);
            float aRaw = aSin * 0.42f + aSaw * 0.28f + aH2 * 0.26f;

            // Distance-darkened low-pass (distant cars sound slightly mellower)
            float aiLpAlpha = 0.06f + v.smoothGain * 0.14f;
            v.lp += (aRaw - v.lp) * aiLpAlpha;

            // Constant-power stereo panning via LUT (0.25 turn = pi/2)
            double panTurns = (static_cast<double>(v.smoothPan) + 1.0) * 0.125;
            float gL = FastSinTurnsA(panTurns + 0.25) * v.smoothGain;
            float gR = FastSinTurnsA(panTurns) * v.smoothGain;
            aiL += v.lp * gL;
            aiR += v.lp * gR;
        }

        // Barrels of the cannon (they keep turning after the last shot) and roar of the nitro
        if (spin_ > 0.01f) {
            spinPhase_ += (70.0 + 390.0 * spin_) * kInvSampleRate; if (spinPhase_ >= 1.0) spinPhase_ -= 1.0;
            const float whirr = static_cast<float>(spinPhase_ * 2.0 - 1.0) * 0.30f + FastSinTurnsA(spinPhase_) * 0.55f;
            eng += whirr * spin_ * 0.16f;
        }
        nitroGain_ += (nitroTarget_ - nitroGain_) * 0.0004f;
        if (nitroGain_ > 0.005f) {
            nitroLp_ += (wnR - nitroLp_) * 0.16f;
            eng += nitroLp_ * nitroGain_ * 1.5f;
        }

        // Soft-limited stereo mix (independent SFX/engine gain + procedural music bus)
        float sfxL = (eng * engineVol + screechL * tireVol + windLpL_ * windVol + rainL * rainVol
                    + wetL * wetRollVol + aiL * aiMaster) * sfxGain;
        float sfxR = (eng * engineVol + screechR * tireVol + windLpR_ * windVol + rainR * rainVol
                    + wetR * wetRollVol + aiR * aiMaster) * sfxGain;
        float mixL = FastTanhA(sfxL + musBufL[i]);
        float mixR = FastTanhA(sfxR + musBufR[i]);

        dst[i * 2]     = static_cast<int16_t>(std::clamp(mixL, -0.98f, 0.98f) * 32000.0f);
        dst[i * 2 + 1] = static_cast<int16_t>(std::clamp(mixR, -0.98f, 0.98f) * 32000.0f);
    }
}

void AudioSystem::UpdateDeathmatch(DeathmatchWorld& dm, const Camera3D& listenerCam, const Settings& settings,
                                   const MusicContext& musicCtx, float frameDt, bool driving, bool isPaused) {
    float safeDt = std::clamp(frameDt, 0.0f, 0.1f);
    // Always advance the music context even without an audio device (keeps the track index in sync)
    musicEngine_.UpdateContext(musicCtx, settings, safeDt);
    if (!ready_) return;

    const float stateScale = isPaused ? kMusic.pauseVolumeScale : (driving ? 1.0f : kMusic.menuVolumeScale);
    const float sfxGain = settings.muted ? 0.0f : std::clamp(settings.masterVolume / 100.0f, 0.0f, 1.0f);
    lastSfxGain_ = sfxGain;
    const float musicGain = settings.muted ? 0.0f
        : (std::clamp(settings.musicVolume / 100.0f, 0.0f, 1.0f) * stateScale);

    const DmCar& p = dm.GetPlayer();
    const float topSpeed = kDM.archetypes[static_cast<int>(p.archetype)].topSpeed;
    const float spdNorm  = std::clamp(std::fabs(p.forwardSpeed) / topSpeed, 0.0f, 1.0f);
    // Gear changes with some hysteresis so that a steady speed never hunts between two gears
    const float gearPos = spdNorm * static_cast<float>(kGearCount);
    if (playerGear_ < kGearCount - 1 && gearPos > static_cast<float>(playerGear_ + 1)) {
        ++playerGear_;
        shiftCutEnv_ = 1.0f;
    } else if (playerGear_ > 0 && gearPos < static_cast<float>(playerGear_) - 0.25f) {
        --playerGear_;
    }
    const float idle = dm.GetCountdown() > 0.0f ? 0.62f * dm.GetIdleThrottle() : 0.0f; // Revved on the start line
    smoothRevs_  += (std::max(RevsInGear(spdNorm, playerGear_), idle) - smoothRevs_) * (idle > 0.0f ? 0.12f : 0.22f);
    smoothSpeed_ += (spdNorm - smoothSpeed_) * 0.18f;
    smoothDrift_ += (p.driftAmount - smoothDrift_) * 0.20f;
    smoothThrot_ += ((p.forwardSpeed > 2.0f || idle > 0.1f ? 0.85f : 0.15f) - smoothThrot_) * 0.20f;
    smoothGround_ = p.airborne ? 0.0f : 1.0f;
    smoothRain_   = 0.75f * dm.GetSky().rain;
    smoothWet_    = smoothRain_;

    const bool enginesOn = driving && !isPaused;
    UpdateNearbyVoices(dm, listenerCam, enginesOn);

    screamWait_  = std::max(0.0f, screamWait_ - safeDt);
    spinHold_    = std::max(0.0f, spinHold_ - safeDt);
    spin_       += ((spinHold_ > 0.0f ? 1.0f : 0.0f) - spin_) * std::min(1.0f, safeDt * (spinHold_ > 0.0f ? 14.0f : 2.6f));
    nitroTarget_ = (p.nitroOn || p.nitroRamTimer > 0.0f) ? 1.0f : 0.0f;

    DmAudioEvents& ev = dm.AudioEvents();
    if (sfxGain > 0.001f && enginesOn) {
        const float vary = 0.01f * static_cast<float>(GetRandomValue(-3, 3));
        if (ev.gatlingMine) {
            ++shotCount_;
            spinHold_ = 0.16f;
            PlaySfx(sfxGatling_[static_cast<size_t>(shotCount_ % kGatlingVariants)], 0.50f, 1.0f + vary + p.gatlingHeat * 0.0008f);
            if (shotCount_ % 3 == 0) PlaySfx(sfxCase_[static_cast<size_t>((shotCount_ / 3) % 3)], 0.16f, 1.0f + 2.0f * vary);
        }
        if (ev.gatlingGain > 0.01f) { // Other cannons: closer = louder and sharper
            ++shotCount_;
            if (ev.gatlingFar < 0.30f) PlaySfx(sfxGatling_[static_cast<size_t>(shotCount_ % kGatlingVariants)], 0.42f * ev.gatlingGain, 0.93f + vary);
            else                       PlaySfx(sfxGatlingFar_[static_cast<size_t>(shotCount_ % kGatlingFar)], 0.70f * ev.gatlingGain, 1.0f + vary);
        }
        if (ev.pedHit) PlaySfx(sfxPedHit_[static_cast<size_t>(GetRandomValue(0, 1))], 0.75f, 1.0f + 3.0f * vary);
        if ((ev.pedScream || ev.pedHit) && screamWait_ <= 0.0f) {
            screamWait_ = 0.01f * static_cast<float>(GetRandomValue(16, 55));
            PlayCry(ev, listenerCam);
        }
        // Missile alarm: slow and dry while aimed at, two harsh tones closer and closer together once it flies
        const DeathmatchWorld::MissileThreat th = dm.GetMissileThreat();
        warnWait_ = std::max(0.0f, warnWait_ - safeDt);
        if (th.chased && !wasChased_) warnWait_ = 0.0f;
        wasChased_ = th.chased;
        if (warnWait_ <= 0.0f && th.chased)       { PlaySfx(sfxWarnMissile_, 0.85f); warnWait_ = std::clamp(0.10f + 0.16f * th.eta, 0.15f, 0.42f); }
        else if (warnWait_ <= 0.0f && th.locking) { PlaySfx(sfxWarnLock_, 0.50f, 1.0f + 0.12f * th.lockProg); warnWait_ = th.lockProg >= 0.99f ? 0.17f : 0.52f - 0.25f * th.lockProg; }
        if (ev.nearMiss)   PlaySfx(sfxNearMiss_, 0.70f, 1.0f + 3.0f * vary);
        if (ev.nitroStart) PlaySfx(sfxNitro_, 0.70f);
        if (ev.ballDrop)   PlaySfx(sfxBallDrop_, 0.75f);
        if (ev.ballHit)    PlaySfx(sfxBallHit_, 0.90f);
        if (ev.countTick) PlaySfx(sfxDmLockOn_, 0.75f, 0.70f);
        if (ev.countGo)   { PlaySfx(sfxDmLockOn_, 0.90f, 1.40f); PlaySfx(sfxDmKill_, 0.55f, 1.25f); }
        if (ev.hookFire)      { PlaySfx(sfxDmMine_, 0.80f, 1.55f); PlaySfx(sfxNearMiss_, 0.55f, 0.75f); }
        if (ev.abilityCharge) PlaySfx(sfxNitro_, 0.32f, 1.7f);
        if (ev.tankerHorn) PlaySfx(sfxHorn_, 0.50f);
        if (ev.bulletHit)        PlaySfx(sfxDmBulletHit_, 0.70f, 0.82f + 0.01f * static_cast<float>(GetRandomValue(0, 36)));
        if (ev.rocketFire)       PlaySfx(sfxDmRocket_, 0.65f);
        if (ev.lockOnTick)       PlaySfx(sfxDmLockOn_, 0.35f);
        if (ev.missileFire)      PlaySfx(sfxDmMissile_, 0.72f);
        if (ev.flaresDeploy)     PlaySfx(sfxDmFlares_, 0.62f);
        if (ev.mineDrop)         PlaySfx(sfxDmMine_, 0.55f);
        if (ev.explosion)        PlaySfx(sfxDmExplosion_, 0.82f);
        if (ev.chainExplosion)   PlaySfx(sfxDmChain_, 0.90f);
        if (ev.buildingCollapse) PlaySfx(sfxDmCollapse_, 0.95f);
    if (ev.buildingTremble)  PlaySfx(sfxDmTremble_, 0.70f);
        if (ev.empPulse)         PlaySfx(sfxDmEmp_, 0.80f);
        if (ev.swap)             { PlaySfx(sfxDmEmp_, 0.60f, 1.65f); PlaySfx(sfxNearMiss_, 0.80f, 0.60f); }
        if (ev.strikeAlarm)      { PlaySfx(sfxWarnMissile_, 0.95f, 0.55f); PlaySfx(sfxDmBlackout_, 0.80f, 0.70f); }
        if (ev.strikeHit)        { PlaySfx(sfxDmExplosion_, 1.0f, 0.60f); PlaySfx(sfxDmNitroRam_, 0.55f, 0.55f); }
        if (ev.potatoStick)      PlaySfx(sfxDmMine_, 0.85f, 1.30f);
        if (ev.potatoTick)       PlaySfx(sfxWarnLock_, 0.60f, 1.35f);
        if (ev.vortexOpen)       { PlaySfx(sfxDmEmp_, 0.75f, 0.45f); PlaySfx(sfxDmTremble_, 0.60f, 0.80f); }
        if (ev.ghostOn)          PlaySfx(sfxDmEmp_, 0.45f, 2.10f);
        if (ev.nitroRamStart)    PlaySfx(sfxDmNitroRam_, 0.78f);
        if (ev.blackoutStart)    PlaySfx(sfxDmBlackout_, 0.85f);
        if (ev.orbitalDrop)      PlaySfx(sfxDmOrbital_, 0.78f);
        if (ev.quake)            { PlaySfx(sfxDmTremble_, 1.0f, 0.62f); PlaySfx(sfxDmCollapse_, 0.45f, 0.55f); }
        if (ev.convoy)           PlaySfx(sfxHorn_, 0.55f, 0.72f);
        if (ev.overdrive)        { PlaySfx(sfxNitro_, 0.85f, 0.8f); PlaySfx(sfxDmNitroRam_, 0.55f, 1.2f); }
        if (ev.slam)             PlaySfx(sfxBallHit_, 0.80f, 1.55f);
        if (ev.pickup)           PlaySfx(sfxDmPickup_, 0.62f);
        if (ev.killConfirm)      PlaySfx(sfxDmKill_, 0.78f);
    }
    ev.Clear();

    static int16_t pcmBuf[kStreamBufFrames * kStreamChannels];
    for (int refills = 0; refills < 2 && IsAudioStreamProcessed(synthStream_); ++refills) {
        FillSynthBuffer(pcmBuf, kStreamBufFrames, sfxGain, musicGain, enginesOn && p.alive, p.archetype);
        UpdateAudioStream(synthStream_, pcmBuf, kStreamBufFrames);
    }
}

} // namespace game
