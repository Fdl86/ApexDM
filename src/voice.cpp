#include "voice.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

#if __has_include("xaudio2_9redist.dll")
#define APEX_VOICE_LIBRARY 1
asm(".section .rdata,\"dr\"\n"
    ".balign 16\n"
    ".globl apex_xaudio_begin\n"
    "apex_xaudio_begin:\n"
    ".incbin \"xaudio2_9redist.dll\"\n"
    ".globl apex_xaudio_end\n"
    "apex_xaudio_end:\n"
    ".byte 0\n"
    ".text\n");
extern "C" const char apex_xaudio_begin[];
extern "C" const char apex_xaudio_end[];
#endif

namespace game {

float VoiceDistanceGain(float meters) {
    return 1.0f - std::clamp((meters - kVoice.nearM) / (kVoice.farM - kVoice.nearM), 0.0f, 1.0f);
}

void VoiceChat::Reset() {
    micOpen_ = false;
    micGain_ = 0.0f;
    localSlot_ = -1;
    localFlags_ = 0;
    killLeft_ = micTail_ = 0.0f;
    killWith_ = -1;
    for (int i = 0; i < kVoiceSlots; ++i) { flags_[i] = 0; target_[i] = 0.0f; level_[i] = 0.0f; muted_[i] = false; }
}

void VoiceChat::OnKill(int killer, int victim) {
    if (killer == victim || localSlot_ < 0 || (killer != localSlot_ && victim != localSlot_)) return;
    const int other = killer == localSlot_ ? victim : killer;
    if (other < 0 || other >= kVoiceSlots) return; // A bot
    // Both must have agreed, else nothing opens on either side
    if (!(localFlags_ & VoiceFlagKill) || !(flags_[other] & VoiceFlagKill) || muted_[other]) return;
    killWith_ = other;
    killLeft_ = kVoice.killSec;
}

void VoiceChat::Update(const Settings& s, const VoiceFrame& f, float dt) {
    const bool live = Allowed(s) && f.connected && f.localSlot >= 0 && f.localSlot < kVoiceSlots;
    localSlot_ = live ? f.localSlot : -1;
    for (int i = 0; i < kVoiceSlots; ++i) flags_[i] = live ? f.flags[i] : 0;

    localFlags_ = 0;
    if (live) {
        localFlags_ |= VoiceFlagOn;
        if (!micCut_ && f.focused) {
            if (s.voiceOnKill) localFlags_ |= VoiceFlagKill;
            if (s.voiceMode == VoiceMode::Open || f.pushToTalk) localFlags_ |= VoiceFlagTalk;
        }
    }

    killLeft_ = std::max(0.0f, killLeft_ - dt);
    if (!(localFlags_ & VoiceFlagKill) || !f.inMatch || killWith_ < 0 || !(flags_[killWith_] & VoiceFlagKill) || muted_[killWith_]) killLeft_ = 0.0f;
    if (killLeft_ <= 0.0f) killWith_ = -1;

    const bool talk = (localFlags_ & VoiceFlagTalk) != 0;
    threshold_ = 0.004f + 0.0011f * static_cast<float>(100 - std::clamp(s.voiceSensitivity, 0, 100));
    micGate_ = talk && s.voiceMode == VoiceMode::Open && !f.pushToTalk && killWith_ < 0;
    micOpen_ = talk || killWith_ >= 0;
    micTail_ = micOpen_ ? kVoice.fadeOutSec + 0.15f : std::max(0.0f, micTail_ - dt);
    if (micTail_ <= 0.0f) micGain_ = 0.0f;

    const float volume = static_cast<float>(std::clamp(s.voiceVolume, 0, 100)) / 100.0f;
    for (int i = 0; i < kVoiceSlots; ++i) {
        float g = 0.0f, side = 0.0f;
        if (live && i != f.localSlot && !muted_[i]) {
            if (i == killWith_) g = kVoice.killGain;
            else if (flags_[i] & VoiceFlagTalk) {
                g    = f.inMatch ? VoiceDistanceGain(f.distance[i]) : 1.0f;
                side = f.inMatch ? std::clamp(f.side[i], -1.0f, 1.0f) : 0.0f;
            }
        }
        target_[i] = g * volume;
        pan_[i]    = side;
        level_[i]  = level_[i].load() * std::max(0.0f, 1.0f - dt * 6.0f);
    }
}

void VoiceChat::FilterMic(int16_t* samples, uint32_t frames, uint32_t rate, uint32_t channels) {
    if (!samples || !frames || !rate || !channels) return;
    double sum = 0.0;
    for (uint32_t i = 0; i < frames * channels; ++i) sum += static_cast<double>(samples[i]) * samples[i];
    const float rms = static_cast<float>(std::sqrt(sum / (frames * channels)) / 32768.0);

    const float blockSec = static_cast<float>(frames) / static_cast<float>(rate);
    gateHold_ = rms >= threshold_.load() ? kVoice.gateHoldSec : std::max(0.0f, gateHold_ - blockSec);
    const bool open = micOpen_.load() && (!micGate_.load() || gateHold_ > 0.0f);

    float gain = micGain_.load();
    const float up = 1.0f / (kVoice.fadeInSec * rate), down = 1.0f / (kVoice.fadeOutSec * rate);
    for (uint32_t i = 0; i < frames; ++i) {
        gain = open ? std::min(1.0f, gain + up) : std::max(0.0f, gain - down);
        for (uint32_t c = 0; c < channels; ++c) samples[i * channels + c] = static_cast<int16_t>(samples[i * channels + c] * gain);
    }
    micGain_ = gain;
}

void VoiceChat::FilterVoice(int slot, int16_t* samples, uint32_t frames, uint32_t rate, uint32_t channels) {
    if (!samples || !frames || !rate || !channels) return;
    if (slot < 0 || slot >= kVoiceSlots) { std::fill(samples, samples + frames * channels, static_cast<int16_t>(0)); return; }
    const float target = target_[slot].load(), pan = pan_[slot].load();
    const float up = 1.0f / (kVoice.fadeInSec * rate), down = 1.0f / (kVoice.fadeOutSec * rate);
    const float release = 1.0f / (0.15f * rate), top = kVoice.limit * 32767.0f;
    const float left  = channels == 2 ? std::min(1.0f, 1.0f - 0.7f * pan) : 1.0f;
    const float right = channels == 2 ? std::min(1.0f, 1.0f + 0.7f * pan) : 1.0f;
    float gain = gain_[slot], squeeze = std::max(0.05f, 1.0f - squeeze_[slot]), peak = 0.0f;
    for (uint32_t i = 0; i < frames; ++i) {
        gain = gain < target ? std::min(target, gain + up) : std::max(target, gain - down);
        float loud = 0.0f;
        for (uint32_t c = 0; c < channels; ++c) loud = std::max(loud, std::fabs(samples[i * channels + c] * gain));
        squeeze = std::min(squeeze + release, loud > top ? top / loud : 1.0f); // Down at once, back slowly
        squeeze = std::min(squeeze, 1.0f);
        for (uint32_t c = 0; c < channels; ++c) {
            const float v = samples[i * channels + c] * gain * squeeze * (c == 0 ? left : c == 1 ? right : 1.0f);
            samples[i * channels + c] = static_cast<int16_t>(std::clamp(v, -32767.0f, 32767.0f));
            peak = std::max(peak, std::fabs(v) / 32767.0f);
        }
    }
    gain_[slot]    = gain;
    squeeze_[slot] = 1.0f - squeeze;
    if (peak > level_[slot].load()) level_[slot] = peak;
}

std::string VoiceLibraryPath(const std::string& gameDir) {
#ifdef APEX_VOICE_LIBRARY
    namespace fs = std::filesystem;
    const auto size = static_cast<std::uintmax_t>(apex_xaudio_end - apex_xaudio_begin);
    const fs::path path = fs::absolute(fs::path(gameDir) / "xaudio2_9redist.dll");
    std::error_code ec;
    if (fs::file_size(path, ec) != size || ec) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(apex_xaudio_begin, static_cast<std::streamsize>(size));
        out.close();
        ec.clear();
        if (!out || fs::file_size(path, ec) != size || ec) return "";
    }
    return path.string();
#else
    (void)gameDir;
    return "";
#endif
}

} // namespace game
