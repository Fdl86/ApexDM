#include "input.h"
#include "raylib.h"

#include <algorithm>
#include <cctype>
#include <cmath>

// Part of GLFW, already inside raylib: gives the letter printed on the key, whatever the keyboard layout
extern "C" const char* glfwGetKeyName(int key, int scancode);

namespace game {

static bool CodeDown(int code) {
    if (code <= 0) return false;
    if (code >= kPadCode)   return IsGamepadAvailable(0) && IsGamepadButtonDown(0, code - kPadCode);
    if (code >= kMouseCode) return IsMouseButtonDown(code - kMouseCode);
    return IsKeyDown(code);
}

static bool CodePressed(int code) {
    if (code <= 0) return false;
    if (code >= kPadCode)   return IsGamepadAvailable(0) && IsGamepadButtonPressed(0, code - kPadCode);
    if (code >= kMouseCode) return IsMouseButtonPressed(code - kMouseCode);
    return IsKeyPressed(code);
}

std::string BindingLabel(int code) {
    if (code <= 0) return "-";
    if (code >= kPadCode) {
        switch (code - kPadCode) {
            case GAMEPAD_BUTTON_LEFT_FACE_UP:     return "Croix H";
            case GAMEPAD_BUTTON_LEFT_FACE_RIGHT:  return "Croix D";
            case GAMEPAD_BUTTON_LEFT_FACE_DOWN:   return "Croix B";
            case GAMEPAD_BUTTON_LEFT_FACE_LEFT:   return "Croix G";
            case GAMEPAD_BUTTON_RIGHT_FACE_UP:    return "Y";
            case GAMEPAD_BUTTON_RIGHT_FACE_RIGHT: return "B";
            case GAMEPAD_BUTTON_RIGHT_FACE_DOWN:  return "A";
            case GAMEPAD_BUTTON_RIGHT_FACE_LEFT:  return "X";
            case GAMEPAD_BUTTON_LEFT_TRIGGER_1:   return "LB";
            case GAMEPAD_BUTTON_LEFT_TRIGGER_2:   return "LT";
            case GAMEPAD_BUTTON_RIGHT_TRIGGER_1:  return "RB";
            case GAMEPAD_BUTTON_RIGHT_TRIGGER_2:  return "RT";
            case GAMEPAD_BUTTON_MIDDLE_LEFT:      return "Select";
            case GAMEPAD_BUTTON_MIDDLE_RIGHT:     return "Start";
            case GAMEPAD_BUTTON_LEFT_THUMB:       return "Stick G";
            case GAMEPAD_BUTTON_RIGHT_THUMB:      return "Stick D";
            default:                              return "Bouton " + std::to_string(code - kPadCode);
        }
    }
    if (code >= kMouseCode) {
        switch (code - kMouseCode) {
            case MOUSE_BUTTON_LEFT:   return "Clic G";
            case MOUSE_BUTTON_RIGHT:  return "Clic D";
            case MOUSE_BUTTON_MIDDLE: return "Molette";
            default:                  return "Souris " + std::to_string(code - kMouseCode + 1);
        }
    }
    if (code >= KEY_F1 && code <= KEY_F12)    return "F" + std::to_string(code - KEY_F1 + 1);
    if (code >= KEY_KP_0 && code <= KEY_KP_9) return "Pave " + std::to_string(code - KEY_KP_0);
    switch (code) {
        case KEY_SPACE:         return "Espace";
        case KEY_ENTER:         return "Entree";
        case KEY_TAB:           return "Tab";
        case KEY_BACKSPACE:     return "Retour";
        case KEY_INSERT:        return "Inser";
        case KEY_DELETE:        return "Suppr";
        case KEY_RIGHT:         return "Fleche D";
        case KEY_LEFT:          return "Fleche G";
        case KEY_DOWN:          return "Fleche B";
        case KEY_UP:            return "Fleche H";
        case KEY_PAGE_UP:       return "Page haut";
        case KEY_PAGE_DOWN:     return "Page bas";
        case KEY_HOME:          return "Debut";
        case KEY_END:           return "Fin";
        case KEY_CAPS_LOCK:     return "Verr. maj";
        case KEY_NUM_LOCK:      return "Verr. num";
        case KEY_LEFT_SHIFT:    return "Maj G";
        case KEY_RIGHT_SHIFT:   return "Maj D";
        case KEY_LEFT_CONTROL:  return "Ctrl G";
        case KEY_RIGHT_CONTROL: return "Ctrl D";
        case KEY_LEFT_ALT:      return "Alt G";
        case KEY_RIGHT_ALT:     return "Alt Gr";
        case KEY_KP_ENTER:      return "Pave Entree";
        case KEY_KP_ADD:        return "Pave +";
        case KEY_KP_SUBTRACT:   return "Pave -";
        case KEY_KP_MULTIPLY:   return "Pave *";
        case KEY_KP_DIVIDE:     return "Pave /";
        case KEY_KP_DECIMAL:    return "Pave .";
        default: break;
    }
    const char* name = IsWindowReady() ? glfwGetKeyName(code, 0) : nullptr;
    if (name && name[0]) {
        std::string out = name;
        for (char& ch : out) if (static_cast<unsigned char>(ch) < 128) ch = static_cast<char>(std::toupper(ch));
        return out;
    }
    if (code > 32 && code < 127) return std::string(1, static_cast<char>(code));
    return "Touche " + std::to_string(code);
}

std::string ActionLabel(const Settings& s, GameAction a, bool gamepad) {
    const ControlBinding& b = s.Bind(a);
    if (gamepad) return BindingLabel(b.pad);
    return BindingLabel(b.key[0] ? b.key[0] : b.key[1]);
}

int PressedBindingCode(int column) {
    if (column == 2) {
        if (!IsGamepadAvailable(0)) return 0;
        for (int b = 1; b <= GAMEPAD_BUTTON_RIGHT_THUMB; ++b) if (IsGamepadButtonPressed(0, b)) return kPadCode + b;
        return 0;
    }
    for (int b = 0; b <= MOUSE_BUTTON_BACK; ++b) if (IsMouseButtonPressed(b)) return kMouseCode + b;
    for (int k = 32; k < 349; ++k) if (IsKeyPressed(k)) return k;
    return 0;
}

static float ApplyDeadzone(float v, float dz) {
    float av = std::fabs(v);
    if (av < dz) return 0.0f;
    float sign = (v < 0.0f) ? -1.0f : 1.0f;
    return sign * ((av - dz) / (1.0f - dz));
}

void InputManager::Update(float dt, float currentSpeedNorm, const Settings& settings) {
    ControlInput out{};

    const float kbSens = std::clamp(settings.kbSteerSensitivity, kControls.kbSteerSensMin, kControls.kbSteerSensMax);
    const float gpSens = std::clamp(settings.gpSteerSensitivity, kControls.gpSteerSensMin, kControls.gpSteerSensMax);
    const float gpDz   = std::clamp(settings.gpStickDeadzone,    kControls.gpDeadzoneMin,  kControls.gpDeadzoneMax);

    auto keyDown = [&](GameAction a)    { const ControlBinding& b = settings.Bind(a); return CodeDown(b.key[0]) || CodeDown(b.key[1]); };
    auto keyPressed = [&](GameAction a) { const ControlBinding& b = settings.Bind(a); return CodePressed(b.key[0]) || CodePressed(b.key[1]); };
    auto padDown = [&](GameAction a)    { return CodeDown(settings.Bind(a).pad); };
    auto padPressed = [&](GameAction a) { return CodePressed(settings.Bind(a).pad); };
    auto pressed = [&](GameAction a)    { return keyPressed(a) || padPressed(a); };

    float kbSteerRaw = 0.0f;
    if (keyDown(GameAction::SteerLeft))  kbSteerRaw -= 1.0f;
    if (keyDown(GameAction::SteerRight)) kbSteerRaw += 1.0f;
    // Smooth keyboard steering scaled by user sensitivity (faster return-to-center, slightly gentler at top speed)
    float steerRate = (kbSteerRaw != 0.0f)
        ? ((6.5f - 1.8f * std::clamp(currentSpeedNorm, 0.0f, 1.0f)) * kbSens)
        : (10.5f * std::max(0.85f, kbSens));
    if (kbSteerRaw != 0.0f && kbSteerRaw * smoothSteer_ < 0.0f) {
        steerRate = 13.0f * kbSens; // Snappy counter-steer for arcade drifts!
    }
    float diff = kbSteerRaw - smoothSteer_;
    float maxStep = steerRate * dt;
    if (std::fabs(diff) <= maxStep) smoothSteer_ = kbSteerRaw;
    else smoothSteer_ += (diff > 0.0f ? maxStep : -maxStep);

    // Progressive keyboard steering curve: gentle near center, firm toward full lock
    float steerAbs = std::clamp(std::fabs(smoothSteer_), 0.0f, 1.0f);
    float steerCurved = ((smoothSteer_ < 0.0f) ? -1.0f : 1.0f) * std::clamp(steerAbs * std::pow(steerAbs, 0.55f) * (0.72f + 0.28f * kbSens), 0.0f, 1.0f);

    out.throttle       = keyDown(GameAction::Throttle) ? 1.0f : 0.0f;
    out.brake          = keyDown(GameAction::Brake) ? 1.0f : 0.0f;
    out.steer          = steerCurved;
    out.toggleCamera   = pressed(GameAction::Camera);
    out.resetCar       = pressed(GameAction::Reset);
    out.lookBack       = keyDown(GameAction::LookBack) || padDown(GameAction::LookBack);
    out.handbrake      = keyDown(GameAction::Handbrake) || padDown(GameAction::Handbrake);
    out.nitro          = keyDown(GameAction::Nitro) || padDown(GameAction::Nitro);
    out.pausePressed   = IsKeyPressed(KEY_ESCAPE) || pressed(GameAction::Pause);
    out.fullscreenKey  = IsKeyPressed(KEY_F11);
    out.nextMusicTrack = pressed(GameAction::NextTrack);
    out.showScores     = keyDown(GameAction::Scores) || padDown(GameAction::Scores);
    out.firePrimary    = keyDown(GameAction::FirePrimary) || padDown(GameAction::FirePrimary);
    out.fireSecondary  = pressed(GameAction::FireSecondary);
    out.useFlares      = pressed(GameAction::Flares);
    out.horn           = pressed(GameAction::Horn);
    out.talk           = keyDown(GameAction::Talk) || padDown(GameAction::Talk);
    out.cutMic         = pressed(GameAction::CutMic);
    if (IsKeyPressed(KEY_ONE)   || IsKeyPressed(KEY_KP_1)) out.quickChatKey = 1;
    else if (IsKeyPressed(KEY_TWO)   || IsKeyPressed(KEY_KP_2)) out.quickChatKey = 2;
    else if (IsKeyPressed(KEY_THREE) || IsKeyPressed(KEY_KP_3)) out.quickChatKey = 3;
    else if (IsKeyPressed(KEY_FOUR)  || IsKeyPressed(KEY_KP_4)) out.quickChatKey = 4;

    out.menuUp      = IsKeyPressed(KEY_UP)    || IsKeyPressed(KEY_W) || IsKeyPressed(KEY_Z);
    out.menuDown    = IsKeyPressed(KEY_DOWN)  || IsKeyPressed(KEY_S);
    out.menuLeft    = IsKeyPressed(KEY_LEFT)  || IsKeyPressed(KEY_A) || IsKeyPressed(KEY_Q);
    out.menuRight   = IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D);
    out.menuConfirm = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE);
    out.menuBack    = IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);

    // --- Gamepad (XInput / standard controller via raylib) ---
    int gp = 0;
    gamepadConnected_ = IsGamepadAvailable(gp);
    if (!gamepadConnected_) {
        rtAxisActive_ = false;
        ltAxisActive_ = false;
    }
    if (gamepadConnected_) {
        float lx = ApplyDeadzone(GetGamepadAxisMovement(gp, GAMEPAD_AXIS_LEFT_X), gpDz);
        float ly = ApplyDeadzone(GetGamepadAxisMovement(gp, GAMEPAD_AXIS_LEFT_Y), std::max(0.30f, gpDz + 0.14f));

        // Triggers range from -1 (released) to +1 (pressed) on XInput/SDL.
        // Guard DirectInput / untouched axes that report exact 0.0f before first press.
        float rtRaw = GetGamepadAxisMovement(gp, GAMEPAD_AXIS_RIGHT_TRIGGER);
        float ltRaw = GetGamepadAxisMovement(gp, GAMEPAD_AXIS_LEFT_TRIGGER);
        if (std::fabs(rtRaw) > 0.0005f) rtAxisActive_ = true;
        if (std::fabs(ltRaw) > 0.0005f) ltAxisActive_ = true;
        float rt = rtAxisActive_ ? std::clamp((rtRaw + 1.0f) * 0.5f, 0.0f, 1.0f) : 0.0f;
        float lt = ltAxisActive_ ? std::clamp((ltRaw + 1.0f) * 0.5f, 0.0f, 1.0f) : 0.0f;
        if (rt < 0.05f) rt = 0.0f;
        if (lt < 0.05f) lt = 0.0f;

        // A trigger is progressive, any other button is all or nothing
        auto analog = [&](GameAction a) {
            const int code = settings.Bind(a).pad;
            if (code == kPadCode + GAMEPAD_BUTTON_RIGHT_TRIGGER_2) return rt;
            if (code == kPadCode + GAMEPAD_BUTTON_LEFT_TRIGGER_2)  return lt;
            return CodeDown(code) ? 1.0f : 0.0f;
        };
        out.throttle = std::max(out.throttle, analog(GameAction::Throttle));
        out.brake    = std::max(out.brake, analog(GameAction::Brake));
        const float padSteer = analog(GameAction::SteerRight) - analog(GameAction::SteerLeft);
        const float stickX   = lx;
        if (padSteer != 0.0f) lx = padSteer;
        if (std::fabs(lx) > 0.01f) {
            // Subtle non-linear response curve scaled by user gamepad sensitivity
            float sign = (lx < 0.0f) ? -1.0f : 1.0f;
            out.steer = sign * std::clamp(std::pow(std::fabs(lx), 1.35f) * gpSens, 0.0f, 1.0f);
        }

        // Gamepad menu navigation with stick edge detection
        bool axisUp    = (ly < -0.55f);
        bool axisDown  = (ly >  0.55f);
        bool axisLeft  = (stickX < -0.55f);
        bool axisRight = (stickX >  0.55f);

        out.menuUp      = out.menuUp      || IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_LEFT_FACE_UP)    || (axisUp && !prevAxisUp_);
        out.menuDown    = out.menuDown    || IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_LEFT_FACE_DOWN)  || (axisDown && !prevAxisDown_);
        out.menuLeft    = out.menuLeft    || IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_LEFT_FACE_LEFT)  || (axisLeft && !prevAxisLeft_);
        out.menuRight   = out.menuRight   || IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || (axisRight && !prevAxisRight_);
        out.menuConfirm = out.menuConfirm || IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_RIGHT_FACE_DOWN) || IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_MIDDLE_RIGHT);
        out.menuBack    = out.menuBack    || IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);

        prevAxisUp_    = axisUp;
        prevAxisDown_  = axisDown;
        prevAxisLeft_  = axisLeft;
        prevAxisRight_ = axisRight;
    }

    state_ = out;
}

} // namespace game
