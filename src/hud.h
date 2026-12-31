#pragma once

#include "frame_pacer.h"
#include "config.h"
#include "city_arena.h"
#include "deathmatch.h"
#include "input.h"
#include "net.h"
#include "profile.h"
#include "raylib.h"
#include <string>

namespace game {

enum class MenuAction : int {
    None = 0,
    OpenDeathmatch,
    OpenGarage,
    StartDeathmatch,
    DmCityChanged,
    OpenMultiplayer,
    MpOpenBrowser,
    MpBrowserRefresh,
    MpBrowserJoin,
    MpCreateOnline,
    MpRetryEos,
    MpCreateLan,
    MpJoinLan,
    MpLeaveLobby,
    MpStartRace,
    MpToggleReady,
    MpHostSettingsChanged,
    MpLocalVehicleChanged,
    MpReturnToLobby,
    ResumeRace,
    RestartRace,

    ReturnToMenu,
    ToggleFullscreen,
    SettingsChanged,
    VoiceChanged,
    NextMusicTrack,
    MeasureGraphics,
    Benchmark,
    QuitApp
};

class HudAndMenus {
public:
    void ResetSelection();


    // Interactive menus: each Update returns the requested action
    MenuAction UpdateMainMenu(const ControlInput& input, Settings& settings, bool& outClickSfx);
    MenuAction UpdateMultiplayerMenu(const ControlInput& input, Settings& settings,
                                     const NetSession& net, bool& outClickSfx);
    MenuAction UpdateServerBrowser(const ControlInput& input, const NetSession& net, bool& outClickSfx);
    MenuAction UpdateLobbyMenu(const ControlInput& input, Settings& settings,
                               NetSession& net, bool& outClickSfx);
    MenuAction UpdatePauseMenu(const ControlInput& input, Settings& settings, CameraMode& camMode,
                               bool& outClickSfx, NetSession* net = nullptr); // net: online match
    MenuAction UpdateDeathmatchMenu(const ControlInput& input, Settings& settings, bool& outClickSfx);
    MenuAction UpdateGarage(const ControlInput& input, Settings& settings, bool& outClickSfx);
    MenuAction UpdateDeathmatchResults(const ControlInput& input, bool& outClickSfx, bool isMultiplayer, bool isHost);

    void DrawMainMenu(const Settings& settings, const PlayerProfile& profile) const;
    void DrawMultiplayerMenu(const Settings& settings, const NetSession& net) const;
    void DrawServerBrowser(const NetSession& net) const;
    void DrawLobbyMenu(const Settings& settings, const NetSession& net) const;
    void DrawPauseMenu(const Settings& settings, CameraMode camMode, const NetSession* net = nullptr) const;
    void DrawVoiceStatus(const Settings& settings, const NetSession& net, bool inMatch) const; // Microphone open or not, who speaks
    void ShowVoiceForShot(int what) { voiceShot_ = what; voicePanel_ = what == 2; }             // 1 = question, 2 = page, 3 = in a match
    void DrawDeathmatchMenu(const Settings& settings, bool gamepad, const Texture2D* garage, const PlayerProfile& profile) const;
    void DrawGarage(const Settings& settings, const Texture2D* garage, const PlayerProfile& profile) const;
    void DrawDeathmatchHUD(const DeathmatchWorld& dm, const CityArena& arena, const Settings& settings,
                           const Camera3D& camera, bool gamepad, const Texture2D* mirrorTex = nullptr,
                           const NetSession* net = nullptr) const;
    void DrawDeathmatchResults(const DeathmatchWorld& dm, const PlayerProfile& profile, bool isHost) const;

    void SyncInputsFromSettings(const Settings& s);
    const std::string& GetLanIpInput() const    { return lanIpInput_; }
    int                GetBrowserSelectedIdx() const { return browserIdx_; }
    void               OpenOptions(int tab) { inOptionsMenu_ = true; optionsTab_ = tab >= 0 && tab < 5 ? tab : 0; } // Screenshots
    bool               InOptions() const { return inOptionsMenu_; }
    void               GetRows(int* r) const { r[0] = mainIdx_; r[1] = dmIdx_; r[2] = mpIdx_; } // The same line stays selected in the game that takes over (prepare.h)
    void               SetRows(const int* r) { mainIdx_ = r[0]; dmIdx_ = r[1]; mpIdx_ = r[2]; }
    bool               IsRebindingKey() const { return rebindingRow_ >= 0; }

    // 0..1: how grey the picture is. Full on the start line, gone soon after GO, back at the end of the match
    static float GreyAmount(const DeathmatchWorld& dm);

    // Short message at the top of the screen (graphics measurement...)
    void ShowNotice(const std::string& text, float seconds) { notice_ = text; noticeTimer_ = seconds; }
    void DrawNotice() const;
    void DrawBenchmark(const struct BenchmarkReport& report, const std::string& path) const; // Table of the measured frame rates
    int  loadingTip = 0;
    bool showScores = false; // Key held: the whole table instead of the rank
    void DrawLoadingScreen(int city, const char* step, float progress, bool canLeave = false) const;
    void DrawCityBackdrop(int city, float progress) const;                     // Skyline drawn without any 3D: behind the menus while the first city loads
    void DrawCityLoading(int city, const char* step, float progress, float alpha) const; // Small bar in the corner of the menus
    void DrawUpdateScreen(const std::string& title, const std::string& detail, float progress) const; // progress < 0: no bar

    // Discreet HUD toast for procedural music track changes ("XX/43 - TITRE")
    void ShowMusicToast(int trackIndex);
    void UpdateMusicToast(float dt);
    void DrawMusicToast() const;
    float DrawFpsCounter(const Settings& settings, float yOverride = -1.0f) const;

private:
    int  mainIdx_       = 0;
    int  optionsIdx_    = 0;
    int  optionsTab_    = 0; // 0 = Graphismes, 1 = Audio, 2 = Controles, 3 = Affichage, 4 = Voix
    bool inOptionsMenu_ = false;
    int  rebindingRow_  = -1; // >= 0 when waiting for a keypress to rebind a control
    int  bindColumn_    = 0;  // 0-1 keyboard and mouse, 2 gamepad
    std::string bindNote_;    // Result of the last change: which action exchanged its key
    int   musicToastTrack_ = -1;
    float musicToastTimer_ = 0.0f;
    std::string notice_;
    float noticeTimer_     = 0.0f;
    float uiTime_          = 0.0f;
    float tabAnim_         = 0.0f;
    float overlayFade_     = 0.0f;
    int   draggingSlider_  = -1;
    mutable float mapRange_          = 140.0f; // Radar zoom, follows the speed smoothly
    mutable float toastAnchorY_      = 16.0f;
    mutable bool  hudDrawnThisFrame_ = false;
    mutable FpsMeter fpsMeter_;
    int  dmIdx_         = 0;
    int  garageIdx_     = 0;
    float copiedAt_     = -10.0f; // "Copied" shown for a moment
    int  mpIdx_         = 0;
    int  browserIdx_    = 0;
    int  lobbyIdx_      = 0;
    int  pauseIdx_      = 0;
    int  resultsIdx_    = 0;
    std::string lanIpInput_ = "127.0.0.1";

    mutable float threatPhase_ = 0.0f; // Beat of the missile alarm

    // Voice (hud_voice.inl)
    bool  voicePanel_   = false; // Page open over the lobby or the pause
    int   voiceIdx_     = 0;
    int   voiceDrag_    = -1;
    int   voiceAskIdx_  = 2;     // On "no" at first
    float voiceAskTime_ = 0.0f;
    int   voiceShot_    = 0;
    void       OpenVoicePanel()  { voicePanel_ = true; voiceIdx_ = 0; voiceDrag_ = -1; }
    void       CloseVoicePanel() { voicePanel_ = false; voiceDrag_ = -1; }
    MenuAction UpdateVoicePage(Rectangle area, const ControlInput& input, Settings& s, NetSession* net, bool& outClickSfx, bool& leave);
    MenuAction UpdateVoicePanel(const ControlInput& input, Settings& s, NetSession* net, bool& outClickSfx);
    MenuAction UpdateVoiceAsk(const ControlInput& input, Settings& s, bool& outClickSfx);
    bool       VoiceAsked(const Settings& s, const NetSession& net) const;
    void       DrawVoicePage(Rectangle area, const Settings& s, const NetSession* net) const;
    void       DrawVoicePanel(const Settings& s, const NetSession* net) const;
    void       DrawVoiceAsk(const Settings& s) const;

    void  DrawQuickChatFeed(const NetSession& net, bool inLobby, float bottomY = 0.0f) const;
    float DrawRearviewMirror(const Texture2D* mirrorTex) const; // Returns its bottom edge (0 = not shown)
};

} // namespace game
