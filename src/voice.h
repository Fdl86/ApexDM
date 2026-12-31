#pragma once

#include "config.h"
#include <atomic>
#include <cstdint>
#include <string>

namespace game {

// Voice between players (Epic lobbies only): who may speak, who is heard and how loud. No network and no device here:
// net.cpp carries the sound and gives every block to FilterMic and FilterVoice, on the audio threads of the Epic SDK.
struct VoiceParams {
    float nearM        = 15.0f; // Full volume up to here, then lower and lower...
    float farM         = 90.0f; // ...down to silence
    float killSec      = 2.5f;  // Both microphones open after a kill between two players
    float killGain     = 1.20f; // 60 on the scale of Epic, where 50 leaves the sound as it is
    float fadeInSec    = 0.10f;
    float fadeOutSec   = 0.25f;
    float gateHoldSec  = 0.35f; // Open microphone: stays open this long after the last loud sound
    float killSfxDuck  = 0.40f; // The rest of the game during the voice of a kill: -8 dB, music -12 dB
    float killMusicDuck = 0.25f;
    float limit        = 0.70f; // A scream never goes above this
};
inline const VoiceParams kVoice{};
inline constexpr int kVoiceSlots = 8;

// What a player tells the others. A player who cut the voice or the microphone never has Kill nor Talk
enum VoiceFlag : uint8_t {
    VoiceFlagOn   = 1, // Uses the voice
    VoiceFlagKill = 2, // Agreed to the voice of a kill
    VoiceFlagTalk = 4  // Speaks to the players around
};

struct VoiceFrame {
    int   localSlot = -1;                // -1: no online game
    bool  connected = false;             // In the voice room of Epic
    bool  pushToTalk = false;            // Key held
    bool  focused   = true;              // The player is in another window: the microphone stays closed
    bool  inMatch   = false;             // Out of a match, everybody is heard at full volume
    float distance[kVoiceSlots] = {};    // From the listener
    float side[kVoiceSlots]     = {};    // -1 left, +1 right
    uint8_t flags[kVoiceSlots]  = {};    // VoiceFlag of the others
};

class VoiceChat {
public:
    // The player agreed, once, and did not cut the voice since
    static bool Allowed(const Settings& s) { return s.voiceConsent == 1 && s.voiceMode != VoiceMode::Off; }

    void Update(const Settings& s, const VoiceFrame& f, float dt);
    void OnKill(int killer, int victim); // Slots of the cars
    void Reset();                        // Left the room: microphone closed at once

    void ToggleMicCut()             { micCut_ = !micCut_; }
    bool MicCut() const             { return micCut_; }
    void ToggleMuted(int slot)      { if (slot >= 0 && slot < kVoiceSlots) muted_[slot] = !muted_[slot]; }
    bool Muted(int slot) const      { return slot >= 0 && slot < kVoiceSlots && muted_[slot]; }
    void ForgetPlayer(int slot)     { if (slot >= 0 && slot < kVoiceSlots) muted_[slot] = false; }

    uint8_t LocalFlags() const      { return localFlags_; }
    bool  MicOpen() const           { return micOpen_.load(); }           // Something may leave this PC
    bool  MicWanted() const         { return micTail_ > 0.0f; }           // Same, end of the fade included
    int   KillPartner() const       { return killLeft_ > 0.0f ? killWith_ : -1; }
    float KillLeft() const          { return killLeft_; }
    bool  Speaking(int slot) const  { return slot >= 0 && slot < kVoiceSlots && level_[slot].load() > 0.012f; }
    float TargetGain(int slot) const { return target_[slot].load(); }
    float Level(int slot) const      { return level_[slot].load(); }

    // Audio threads. Samples interleaved, 16 bits, changed in place
    void FilterMic(int16_t* samples, uint32_t frames, uint32_t rate, uint32_t channels);
    void FilterVoice(int slot, int16_t* samples, uint32_t frames, uint32_t rate, uint32_t channels); // slot -1: unknown, silent

private:
    bool  micCut_ = false;
    bool  muted_[kVoiceSlots] = {};
    int   localSlot_ = -1;
    uint8_t localFlags_ = 0;
    uint8_t flags_[kVoiceSlots] = {};
    float killLeft_ = 0.0f;
    int   killWith_ = -1;
    float micTail_  = 0.0f;

    std::atomic<bool>  micOpen_{ false };
    std::atomic<bool>  micGate_{ false };  // Open microphone: only above the threshold
    std::atomic<float> threshold_{ 0.02f };
    std::atomic<float> micGain_{ 0.0f };
    float              gateHold_ = 0.0f;   // Audio thread of the microphone only
    std::atomic<float> target_[kVoiceSlots]{};
    std::atomic<float> pan_[kVoiceSlots]{};
    std::atomic<float> level_[kVoiceSlots]{};
    float              gain_[kVoiceSlots] = {}; // Audio thread of the voices only
    float              squeeze_[kVoiceSlots] = {};
};

float VoiceDistanceGain(float meters);

// xaudio2_9redist.dll (Microsoft), asked by the voice of Epic, is carried inside game.exe: an update from 3.9.0 only
// copies the files it knows. Written next to the game when the voice needs it. Empty: not available
std::string VoiceLibraryPath(const std::string& gameDir);

} // namespace game
