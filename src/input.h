#pragma once

#include "config.h"
#include <string>

namespace game {

struct ControlInput {
    float throttle       = 0.0f;  // 0..1
    float brake          = 0.0f;  // 0..1
    float steer          = 0.0f;  // -1 (left) .. +1 (right)
    bool  toggleCamera   = false; // Rising edge
    bool  resetCar       = false; // Rising edge
    bool  lookBack       = false; // Held
    bool  handbrake      = false; // Held (rear wheels locked, launches a drift)
    bool  nitro          = false; // Held
    bool  pausePressed   = false; // Rising edge
    bool  fullscreenKey  = false; // Rising edge
    bool  nextMusicTrack = false; // Rising edge: skip to next procedural music track
    bool  showScores     = false; // Held
    int   quickChatKey   = 0;     // 1..4 rising edge for multiplayer quick chat (0 = none)

    // Deathmatch combat controls
    bool  firePrimary    = false; // Held (gatling)
    bool  fireSecondary  = false; // Rising edge (secondary weapon)
    bool  useFlares      = false; // Rising edge (countermeasures)
    bool  horn           = false; // Rising edge
    bool  talk           = false; // Held: push to talk
    bool  cutMic         = false; // Rising edge: microphone cut or given back

    // Menu navigation
    bool  menuUp         = false;
    bool  menuDown       = false;
    bool  menuLeft       = false;
    bool  menuRight      = false;
    bool  menuConfirm    = false;
    bool  menuBack       = false;
};

// Names of the keys as printed on the player's keyboard, "Clic G", "LB"...
std::string BindingLabel(int code);
// Main key of an action, for the help texts (first keyboard key, or gamepad button)
std::string ActionLabel(const Settings& s, GameAction a, bool gamepad);
// Key or button pressed during this frame, 0 if none (column: 0-1 keyboard and mouse, 2 gamepad)
int PressedBindingCode(int column);

class InputManager {
public:
    void Update(float dt, float currentSpeedNorm, const Settings& settings);
    const ControlInput& Get() const { return state_; }
    bool IsGamepadConnected() const { return gamepadConnected_; }

private:
    ControlInput state_{};
    float smoothSteer_      = 0.0f;
    bool  gamepadConnected_ = false;
    bool  prevAxisUp_       = false;
    bool  prevAxisDown_     = false;
    bool  prevAxisLeft_     = false;
    bool  prevAxisRight_    = false;
    bool  rtAxisActive_     = false;
    bool  ltAxisActive_     = false;
};

} // namespace game
