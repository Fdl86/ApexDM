#include "frame_pacer.h"
#include "audio.h"
#include "city_arena.h"
#include "autoscale.h"
#include "config.h"
#include "deathmatch.h"
#include "deathmatch_tests.h"
#include "hud.h"
#include "input.h"
#include "music.h"
#include "net.h"
#include "persistence.h"
#include "profile.h"
#include "renderer.h"
#include "update.h"
#include "vehicles.h"

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <fstream>
#include <vector>

using namespace game;

namespace {

// Command line:
//   --deathmatch            starts directly in a match with the saved settings
//   --city N | --seed N | --ambiance N | --car N | --look N | --bots N | --quality standard|realistic   (this run only)
//   --dm-test               combat, city, AI and network checks without any window
//   --smoke-test            same checks + shaders, saves, music and rendering, then exits
//   --version               prints the version and exits
//   --no-update             does not look for a newer release   (--updated: same, given by the updater to the new game)
//   --update-test URL       looks for the release on a web server of this PC (http://127.0.0.1:port/)
//   --eos-check | --eos-clean   Epic sign-in test | deletion of the anonymous Epic DeviceID
//   --shot file.png         renders a few seconds and saves one picture, then exits (development)
//       --screen menu|options|setup|multi|browser|lobby|hud|pause|results   --at seconds   --cam 0..3
//       --level 0..3 (graphics level)   --demo 1..5 (collapse, wrecking ball, tanker, spikes, walker: staged, with its own camera)
//       --view x,y,z,tx,ty,tz (fixed camera)   --size WxH   --weapon 1..6 (always loaded)
struct Options {
    bool        smokeTest  = false;
    bool        startMatch = false;
    std::string shotFile;
    std::string screen     = "hud";
    float       shotAt     = 3.0f;
    int         cam        = 0;
    bool        planView = false;
    float       sky = -1.0f, blackout = -1.0f;
    bool        hasView    = false;
    float       view[6]    = {};
    int         width      = 1280;
    int         height     = 720;
    int         seed       = -1;
    int         city       = -1;
    int         ambiance   = -1;
    int         car        = -1;
    int         look       = -1;
    int         weapon     = -1;
    int         bots       = -1;
    int         quality    = -1;
    int         level      = -1;  // Graphics level 0..3
    int         demo       = 0;   // Staged event, see above
    bool        noUpdate   = false;
    std::string updateTest;        // Local web server standing for GitHub
    bool IsDevRun() const { return smokeTest || !shotFile.empty(); } // Never touches the player's saves
};

Options ParseOptions(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const char* v = (i + 1 < argc) ? argv[i + 1] : "";
        if      (a == "--smoke-test") o.smokeTest = true;
        else if (a == "--deathmatch") o.startMatch = true;
        else if (a == "--no-update" || a == "--updated") o.noUpdate = true;
        else if (a == "--update-test") { o.updateTest = v; ++i; }
        else if (a == "--shot")       { o.shotFile = v; ++i; }
        else if (a == "--screen")     { o.screen = v; ++i; }
        else if (a == "--at")         { o.shotAt = static_cast<float>(std::atof(v)); ++i; }
        else if (a == "--cam")        { o.cam = std::atoi(v); ++i; }
        else if (a == "--seed")       { o.seed = std::atoi(v); ++i; }
        else if (a == "--city")       { o.city = std::atoi(v); ++i; }
        else if (a == "--ambiance")   { o.ambiance = std::atoi(v); ++i; }
        else if (a == "--sky")        { o.sky = static_cast<float>(std::atof(v)); ++i; }      // Clock of the dynamic mode
        else if (a == "--blackout")   { o.blackout = static_cast<float>(std::atof(v)); ++i; } // Seconds left
        else if (a == "--car")        { o.car = std::atoi(v); ++i; }
        else if (a == "--weapon")     { o.weapon = std::atoi(v); ++i; }
        else if (a == "--look")       { o.look = std::atoi(v); ++i; }
        else if (a == "--bots")       { o.bots = std::atoi(v); ++i; }
        else if (a == "--quality")    { o.quality = (std::strcmp(v, "standard") == 0) ? 0 : 1; ++i; }
        else if (a == "--level")      { o.level = std::atoi(v); ++i; }
        else if (a == "--demo")       { o.demo = std::atoi(v); ++i; }
        else if (a == "--size")       { std::sscanf(v, "%dx%d", &o.width, &o.height); ++i; }
        else if (a == "--plan") o.planView = true; // --view in plan coordinates (straight city, height above the street)
        else if (a == "--view") {
            o.hasView = std::sscanf(v, "%f,%f,%f,%f,%f,%f", &o.view[0], &o.view[1], &o.view[2], &o.view[3], &o.view[4], &o.view[5]) == 6;
            ++i;
        }
    }
    return o;
}

// Epic Online Services without any window: sign-in, then a whole online exchange between two anonymous players
// of this PC (lobby created, found in the browser, joined, match started, car packets both ways).
// clean: only deletes the anonymous DeviceID stored by the Epic SDK in the Windows profile
int RunEosCheck(bool clean) {
    SetTraceLogLevel(LOG_NONE);
    Persistence store;
    store.Init();
    NetSession host, guest;
    host.Init(store.GetSavesDir());
    guest.Init(store.GetSavesDir());
    auto waitFor = [&](float seconds, auto done) {
        for (int t = 0; t < static_cast<int>(seconds * 100.0f) && !done(); ++t) {
            host.Update(0.01f);
            guest.Update(0.01f);
            std::this_thread::sleep_for(std::chrono::milliseconds(10)); // raylib timers need a window
        }
        return done();
    };
    auto report = [](const char* what, bool ok, const std::string& detail) {
        std::printf("%-34s : %s%s%s\n", what, ok ? "OK" : "ECHEC", detail.empty() ? "" : "  ", detail.c_str());
        std::fflush(stdout);
        return ok;
    };

    host.EnsureEosInitialized("HOTE TEST");
    waitFor(15.0f, [&] { return host.GetState() != NetConnState::Initializing; });
    bool ok = report("Connexion Epic Online Services", host.IsEosLoggedIn(), host.IsEosLoggedIn() ? "" : host.GetStatusMessage());
    if (clean) {
        ok = report("Effacement du DeviceID", host.ForgetEosDeviceId(5.0f), "");
        host.Shutdown();
        return ok ? 0 : 16;
    }
    if (!ok) return 16;

    Settings hs, gs;
    std::snprintf(hs.playerName, sizeof(hs.playerName), "HOTE TEST");
    std::snprintf(gs.playerName, sizeof(gs.playerName), "INVITE TEST");
    ok = host.CreateOnlineLobby(hs) && waitFor(15.0f, [&] { return host.GetState() != NetConnState::CreatingLobby; }) && host.GetState() == NetConnState::InLobby;
    report("Creation d'un salon en ligne", ok, ok ? "" : host.GetStatusMessage());

    // A second player on the same PC needs an identity of its own: only possible when this run created the first one
    if (ok && !host.WasEosDeviceIdCreated()) {
        std::printf("Second joueur non teste : un DeviceID Epic existait deja sur ce PC\n");
    } else if (ok) {
        host.ForgetEosDeviceId(5.0f);
        guest.EnsureEosInitialized("INVITE TEST");
        waitFor(15.0f, [&] { return guest.GetState() != NetConnState::Initializing; });
        ok = report("Connexion du second joueur", guest.IsEosLoggedIn(), guest.IsEosLoggedIn() ? "" : guest.GetStatusMessage());
        const std::string room = host.GetRoomCode();
        auto listed = [&] {
            for (const auto& e : guest.GetDiscoveredServers()) if (e.backend == NetBackend::EosP2P && e.address == room) return true;
            return false;
        };
        if (ok) {
            guest.StartServerBrowse();
            ok = report("Salon visible dans le navigateur", waitFor(20.0f, listed), "");
        }
        if (ok) {
            ok = guest.JoinOnlineLobby(room, gs) && waitFor(20.0f, [&] { return guest.GetLocalSlot() == 1 && guest.GetConnectedCount() == 2 && host.GetConnectedCount() == 2; });
            report("Second joueur dans le salon", ok, ok ? "" : guest.GetStatusMessage());
        }
        if (ok) {
            NetRaceConfig cfg{};
            int slot = -1;
            ok = host.HostStartRace(77u) && waitFor(10.0f, [&] { return slot == 1 || guest.ConsumeRaceStartedEvent(cfg, slot); }) && slot == 1;
            report("Depart de la partie", ok, "");
        }
        if (ok) {
            int sent = 0, atHost = 0, atGuest = 0, tick = 0;
            std::vector<NetCarPacket> in;
            waitFor(8.0f, [&] {
                if (tick < 500 && tick % 5 == 0) { // 20 Hz, like the game
                    NetCarPacket a, b;
                    a.carId = 0; b.carId = 1;
                    host.HostBroadcastCarStates({ a });
                    guest.SendLocalCarState(b);
                    ++sent;
                }
                ++tick;
                host.ConsumeCarPackets(in);  atHost  += static_cast<int>(in.size());
                guest.ConsumeCarPackets(in); atGuest += static_cast<int>(in.size());
                return false;
            });
            ok = atHost > sent / 2 && atGuest > sent / 2;
            char txt[120];
            std::snprintf(txt, sizeof(txt), "(%d envoyes, %d recus par l'hote, %d par l'invite, ping %d ms)", sent, atHost, atGuest, guest.GetLocalPingMs());
            report("Echange des positions", ok, txt);
        }
        if (ok) {
            guest.LeaveLobby();
            ok = report("Depart d'un joueur vu par l'hote", waitFor(10.0f, [&] { return host.GetConnectedCount() == 1; }), "");
        }
    }
    host.LeaveLobby();
    waitFor(1.0f, [] { return false; }); // Lets Epic close the lobby
    guest.Shutdown();
    host.Shutdown();
    std::fflush(stdout);
    return ok ? 0 : 16;
}
// Settings and profile survive a save / load cycle (in a temporary folder inside saves\)
bool TestPersistence(const std::string& savesDir) {
    const std::filesystem::path dir = std::filesystem::path(savesDir) / "_smoke_tmp";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    Persistence p;
    p.InitInDir(dir.string());
    Settings w;
    w.musicVolume = 65; w.musicMode = MusicMode::Manual; w.musicTrackIndex = 34;
    w.dmCitySeed = 4321; w.dmCity = DmCity::HongKong; w.dmAmbiance = DmAmbiance::Sunny; w.dmBotCount = 8; w.antialiasing = AntiAliasing::MSAA;
    ApplyGraphicsLevel(w, 1);
    w.autoScale = true; w.playerSpikes = false; w.showBlood = true; w.autoUpdate = false;
    AssignBinding(w, static_cast<int>(GameAction::Handbrake), 0, KEY_H);
    AssignBinding(w, static_cast<int>(GameAction::Flares), 0, kMouseCode + MOUSE_BUTTON_MIDDLE);
    AssignBinding(w, static_cast<int>(GameAction::Nitro), 2, kPadCode + GAMEPAD_BUTTON_RIGHT_THUMB);
    p.SaveSettings(w);
    Settings r;
    p.LoadSettings(r);
    bool ok = r.musicVolume == 65 && r.musicMode == MusicMode::Manual && r.musicTrackIndex == 34 && r.dmCitySeed == 4321 && r.dmCity == DmCity::HongKong && r.dmAmbiance == DmAmbiance::Sunny
           && r.dmBotCount == 8 && r.antialiasing == AntiAliasing::MSAA && GetGraphicsLevel(r) == GraphicsLevel::Medium
           && r.autoScale && !r.playerSpikes && r.showBlood && !r.autoUpdate;
    for (int a = 0; a < kActionCount; ++a) for (int c = 0; c < 3; ++c) ok = ok && r.binds[a].Slot(c) == w.binds[a].Slot(c);
    // A file from before 3.6: same picture as before, and its three keys
    {
        std::ofstream old(dir / "config.ini", std::ios::trunc);
        old << "visualQuality=1\nkeyCamera=75\nkeyHandbrake=70\nkeyReset=82\n";
    }
    Settings o;
    p.LoadSettings(o);
    ok = ok && GetGraphicsLevel(o) == GraphicsLevel::Ultra && !o.autoScale && o.Bind(GameAction::Camera).key[0] == KEY_K
            && o.Bind(GameAction::Handbrake).key[0] == KEY_F && o.Bind(GameAction::Reset).key[0] == 0;
    // A 3.7 file keeps its flares key and any chosen key; a 3.8.0 file, where flares had none, gets F and B back unless they are taken
    {
        std::ofstream old(dir / "config.ini", std::ios::trunc);
        old << "bind_flares=" << KEY_F << ",0," << kPadCode + GAMEPAD_BUTTON_RIGHT_FACE_RIGHT << "\nbind_reset=" << KEY_T << ",0,0\nbind_nitro=" << KEY_LEFT_SHIFT << ",0,0\n";
    }
    Settings o2;
    p.LoadSettings(o2);
    ok = ok && o2.Bind(GameAction::Flares).key[0] == KEY_F && o2.Bind(GameAction::Flares).pad == kPadCode + GAMEPAD_BUTTON_RIGHT_FACE_RIGHT && o2.Bind(GameAction::Reset).key[0] == KEY_T && o2.Bind(GameAction::Nitro).key[0] == KEY_LEFT_SHIFT;

    for (int taken = 0; taken < 2; ++taken) {
        { std::ofstream old(dir / "config.ini", std::ios::trunc); old << "controlsRev=2\nbind_flares=0,0,0\nbind_camera=" << (taken ? KEY_F : KEY_C) << ",0,0\n"; }
        Settings o3;
        p.LoadSettings(o3);
        ok = ok && o3.Bind(GameAction::Flares).key[0] == (taken ? 0 : KEY_F) && o3.Bind(GameAction::Camera).key[0] == (taken ? KEY_F : KEY_C);
    }

    PlayerProfile pw, pr;
    ApplyDeathmatchToProfile(pw, 1, 9, 2, 1, 1);
    p.SaveProfile(pw);
    p.LoadProfile(pr);
    ok = ok && pw.xp > 0 && pr.xp == pw.xp && pr.wins == 1 && pr.kills == 9 && pr.matches == 1;
    std::filesystem::remove_all(dir, ec);
    TraceLog(ok ? LOG_INFO : LOG_ERROR, "[SAVE-TEST] reglages et profil [%s]", ok ? "OK" : "FAIL");
    return ok;
}

// Every track gives a finite, bounded and audible signal
bool TestMusic() {
    std::vector<float> l(2048), r(2048);
    MusicEngine engine;
    int passed = 0;
    for (int t = 0; t < kMusicTrackCount; ++t) {
        engine.SelectTrack(t, true);
        double sum = 0.0;
        bool ok = true;
        for (int b = 0; b < 24; ++b) {
            engine.RenderStereo(l.data(), r.data(), 2048, 44100, 1.0f);
            for (size_t i = 0; i < l.size(); ++i) {
                if (!std::isfinite(l[i]) || !std::isfinite(r[i]) || std::fabs(l[i]) > 1.0f || std::fabs(r[i]) > 1.0f) ok = false;
                sum += l[i] * l[i];
            }
        }
        if (ok && std::sqrt(sum / (24.0 * 2048.0)) > 0.002) ++passed;
    }
    const bool ok = (passed == kMusicTrackCount);
    TraceLog(ok ? LOG_INFO : LOG_ERROR, "[MUSIC-TEST] %d/%d pistes [%s]", passed, kMusicTrackCount, ok ? "OK" : "FAIL");
    return ok;
}

// One picture of --smoke-test: a screen drawn with a set of graphics options
struct RenderStage {
    const char*      name;
    AppState         state;
    game::CameraMode cam;
    DmCity           city;
    DmAmbiance       ambiance;
    VisualQuality    quality;
    bool             cel, ink, post, mirror;
    AntiAliasing     aa;
    int              level = 3; // Graphics level: Low, Medium, High, Ultra
};

const RenderStage kRenderStages[] = {
    { "menu",           AppState::Menu,           game::CameraMode::Chase,      DmCity::Neon,     DmAmbiance::CyberNight, VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
    { "preparation",    AppState::DeathmatchMenu, game::CameraMode::Chase,      DmCity::Miami,    DmAmbiance::Sunny,      VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
    { "combat pluie",   AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Realistic, false, false, true,  true,  AntiAliasing::FXAA },
    { "cockpit cel",    AppState::Racing,         game::CameraMode::Cockpit,    DmCity::Neon,     DmAmbiance::CyberNight, VisualQuality::Realistic, true,  false, true,  false, AntiAliasing::MSAA },
    { "contours",       AppState::Racing,         game::CameraMode::ChaseClose, DmCity::Miami,    DmAmbiance::Sunny,      VisualQuality::Realistic, false, true,  true,  false, AntiAliasing::Off },
    { "standard",       AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Standard,  false, false, false, false, AntiAliasing::Off },
    { "standard msaa",  AppState::Racing,         game::CameraMode::ChaseClose, DmCity::Neon,     DmAmbiance::CyberNight, VisualQuality::Standard,  false, true,  false, true,  AntiAliasing::MSAA },
    { "niveau bas",     AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Standard,  false, false, false, false, AntiAliasing::Off,  0 },
    { "niveau moyen",   AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA, 1 },
    { "niveau eleve",   AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Realistic, false, false, true,  true,  AntiAliasing::FXAA, 2 },
    { "pause",          AppState::Paused,         game::CameraMode::Chase,      DmCity::Neon,     DmAmbiance::Dusk,       VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
    { "resultats",      AppState::Results,        game::CameraMode::Chase,      DmCity::Neon,     DmAmbiance::NeonRain,   VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
};
constexpr int kRenderStageCount = static_cast<int>(sizeof(kRenderStages) / sizeof(kRenderStages[0]));
constexpr int kRenderStageFrames = 120;
constexpr int kRenderStageWarmup = 30; // Not timed: the driver is still receiving the meshes of the city

} // namespace

int main(int argc, char** argv) {
    const Options opt = ParseOptions(argc, argv);
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0) { std::printf("%s\n", GameVersionText()); return 0; }
        if (std::strcmp(argv[i], "--dm-test") == 0)   return RunDeathmatchTests(false) ? 0 : 15;
        if (std::strcmp(argv[i], "--eos-check") == 0) return RunEosCheck(false);
        if (std::strcmp(argv[i], "--eos-clean") == 0) return RunEosCheck(true);
    }
    const bool smokeTest = opt.smokeTest;
    const bool shotMode  = !opt.shotFile.empty();
    const bool devRun    = opt.IsDevRun();
    // Before the window opens: Windows closes a window that stays silent during these long checks
    const bool rulesOk   = !smokeTest || RunDeathmatchTests(true);

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | (devRun ? 0 : FLAG_VSYNC_HINT));
    InitWindow(opt.width, opt.height, kGameTitle);
    SetExitKey(KEY_NULL); // Escape opens the pause menu
    SetTargetFPS(devRun ? 0 : 120); // The smoke test shows the real headroom

    Persistence   persistence;
    Settings      settings;
    PlayerProfile profile;
    persistence.Init();
    if (!devRun) persistence.LoadSettings(settings);
    persistence.LoadProfile(profile);
    if (opt.seed >= 0)     settings.dmCitySeed         = static_cast<uint32_t>(opt.seed);
    if (opt.city >= 0) {
        settings.dmCity     = static_cast<DmCity>(opt.city % kDmCityCount);
        settings.dmAmbiance = DmCityAmbiance(settings.dmCity);
    }
    if (opt.ambiance >= 0) settings.dmAmbiance         = static_cast<DmAmbiance>(opt.ambiance % kDmAmbianceCount);
    if (opt.car >= 0)      settings.dmVehicleArchetype = static_cast<DmArchetype>(opt.car % kDmArchetypeCount);
    if (opt.look >= 0)     settings.playerLook         = opt.look & 0xFFFF;
    if (opt.level >= 0)    ApplyGraphicsLevel(settings, opt.level);
    if (opt.bots >= 2)     settings.dmBotCount         = std::min(opt.bots, 12);
    if (opt.quality >= 0)  settings.visualQuality      = opt.quality ? VisualQuality::Realistic : VisualQuality::Standard;
    auto saveSettings = [&]() { if (!devRun) persistence.SaveSettings(settings); };

    auto applyFullscreen = [&](bool want) {
        // Borderless: native resolution of the current monitor, previous window restored when toggled off
        if (want != IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE)) ToggleBorderlessWindowed();
    };
    auto applyDisplaySync = [&](bool vsyncOn, int fpsCap) {
        if (vsyncOn) SetWindowState(FLAG_VSYNC_HINT);
        else         ClearWindowState(FLAG_VSYNC_HINT);
        // Vertical sync already paces the frames: a second limiter on top of it would fight against it
        const int hz = GetMonitorRefreshRate(GetCurrentMonitor());
        SetTargetFPS((vsyncOn && hz > 0 && fpsCap >= hz) ? 0 : fpsCap);
    };
    Updater updater; // Asks GitHub while the game loads
    if (!devRun && !opt.noUpdate && settings.autoUpdate) updater.Start(opt.updateTest);
    const double launchTime = GetTime();
    if (!devRun) {
        if (settings.fullscreen) applyFullscreen(true);
        applyDisplaySync(settings.vsync, settings.fpsLimit);
    }

    VehicleAssets vehicles;
    vehicles.Build();
    Renderer renderer;
    renderer.Init(vehicles);
    AudioSystem audio;
    audio.Init();
    InputManager input;
    HudAndMenus  ui;
    NetSession   net;
    net.Init(persistence.GetSavesDir());
    ui.SyncInputsFromSettings(settings);

    // Newer release: installed before the first menu, then the new game takes over. Without an answer in time, the game starts
    bool updateNotice = false;
    {
        auto screen = [&](const std::string& title, const std::string& detail, float progress) {
            BeginDrawing();
            ClearBackground(Color{ 8, 10, 20, 255 });
            ui.DrawUpdateScreen(title, detail, progress);
            EndDrawing();
        };
        while (updater.GetState() == UpdateState::Checking && GetTime() - launchTime < 4.0 && !WindowShouldClose()) screen("APEX DEATHMATCH", "Recherche d'une mise a jour...", -1.0f);
        if (updater.GetState() == UpdateState::Available) {
            updater.Download();
            const std::string title = "MISE A JOUR " + updater.GetOnlineVersion();
            while (updater.GetState() == UpdateState::Downloading) {
                if (IsKeyPressed(KEY_ESCAPE) || WindowShouldClose()) updater.Cancel();
                screen(title, "Telechargement : " + std::to_string(static_cast<int>(updater.GetProgress() * 100.0f)) + " %   (Echap : plus tard)", updater.GetProgress());
            }
            if (updater.GetState() == UpdateState::Ready) screen(title, "Installation, le jeu va redemarrer...", 1.0f);
            if (updater.InstallAndRelaunch(argc, argv)) {
                audio.Shutdown();
                renderer.Shutdown();
                vehicles.Unload();
                CloseWindow();
                return 0;
            }
            ui.ShowNotice("MISE A JOUR NON INSTALLEE : " + updater.GetError(), 6.0f);
        }
        updateNotice = updater.GetState() == UpdateState::Checking;
    }

    int exitCode = 0;
    if (smokeTest) {
        const bool shadersOk = renderer.AreShadersReady() && renderer.ArePostFxReady();
        TraceLog(shadersOk ? LOG_INFO : LOG_ERROR, "[SHADER-TEST] eclairage, ciel, post-traitement [%s]", shadersOk ? "OK" : "FAIL");
        bool modelsOk = true;
        for (int k = 0; k < kDmArchetypeCount; ++k) {
            for (int look = 0; look < 65536; look += 1637) { // 41 styles per archetype
                const VehicleModelSet& v = vehicles.GetCar(static_cast<DmArchetype>(k), look);
                const Model* parts[] = { &v.primaryBody, &v.cabinPrimaryBody, &v.detailBody, &v.glassBody, &v.frontWheel, &v.rearWheel, &v.frontPart.detail };
                for (const Model* m : parts) modelsOk = modelsOk && m->meshCount > 0 && m->meshes[0].vertexCount > 0;
            }
        }
        const WeaponModelSet& w = vehicles.Weapons();
        for (const Model* m : { &w.turretBase, &w.turretBarrel, &w.rocket, &w.missile, &w.microRocket, &w.mine, &w.rocketPod[0], &w.rocketPod[1], &w.rocketPod[2],
                                &w.missileRail[0], &w.missileRail[1], &w.missileRail[2], &w.orbitalPod[0], &w.orbitalPod[1], &w.orbitalPod[2],
                                &w.ramBlade, &w.mineRack, &w.mineHatch, &w.flareBox, &w.empCoil, &w.nitroRig, &w.weaponCrate, &w.repairKit }) modelsOk = modelsOk && m->meshCount > 0;
        TraceLog(modelsOk ? LOG_INFO : LOG_ERROR, "[MODEL-TEST] %d vehicules x 41 styles et 23 pieces d'armement [%s]", kDmArchetypeCount, modelsOk ? "OK" : "FAIL");
        if (!modelsOk)                                   exitCode = 12;
        if (!shadersOk)                                  exitCode = 8;
        if (!TestPersistence(persistence.GetSavesDir())) exitCode = 10;
        if (!TestMusic())                                exitCode = 28;
        if (!rulesOk)                                    exitCode = 30;
    }

    // --- Match in progress. Menus show a match between AI cars (spectate) in the background
    AppState         appState = AppState::Menu;
    game::CameraMode camMode  = settings.cameraMode;
    CityArena        city;
    DeathmatchWorld  dm;
    Settings         dmSettings = settings; // Rules of the running match (from the host in multiplayer)
    float accumulator   = 0.0f;
    bool  shouldQuit    = false;
    bool  resultsSaved  = false;
    bool  spectate      = false;
    float endTimer      = 0.0f;
    float resultsClock  = 0.0f;
    float rebuildDelay  = 0.0f;
    float carSendAccum  = 0.0f;
    float scoreSendAccum = 0.0f;
    bool  humanSlot[8]  = {};
    bool  latchedFire2  = false; // Presses kept until the next physics step: never lost, never doubled
    bool  latchedFlares = false;
    bool  latchedFire1  = false, latchedNitro = false; // A quick tap counts, even between two steps
    bool  latchedReset  = false;
    bool  lobbyReady    = false;
    float lobbyVehicleSyncTimer = 0.0f;
    int   lastTrackIdx  = settings.musicTrackIndex;
    std::vector<NetDmFirePacket>  netFires;
    std::vector<NetDmEventPacket> netEvents;
    std::vector<NetCarPacket>     netCars;
    std::vector<NetDmPedPacket>   netPeds;

    auto musicContext = [&]() {
        MusicContext mc{};
        mc.appState        = appState;
        mc.dmHighIntensity = !spectate && dm.IsHighIntensityMusic();
        return mc;
    };

    auto nextMusicTrack = [&]() {
        settings.musicTrackIndex = lastTrackIdx = audio.NextMusicTrack(musicContext(), settings.musicMode);
        if (settings.musicMode == MusicMode::Manual || settings.musicMode == MusicMode::Loop) saveSettings();
        ui.ShowMusicToast(lastTrackIdx);
    };

    auto settingsChanged = [&]() {
        camMode = settings.cameraMode;
        if (!devRun) applyDisplaySync(settings.vsync, settings.fpsLimit);
        if (settings.musicTrackIndex != lastTrackIdx) {
            lastTrackIdx = settings.musicTrackIndex;
            audio.SelectMusicTrack(lastTrackIdx, false);
            ui.ShowMusicToast(lastTrackIdx);
        }
        saveSettings();
    };

    auto ensureCityBuilt = [&](const Settings& s) {
        if (city.IsGpuReady() && city.GetSeed() == s.dmCitySeed && city.GetCity() == s.dmCity) return;
        const double t0 = GetTime();
        city.BuildCPUOnly(s.dmCitySeed, s.dmCity);
        const double t1 = GetTime();
        renderer.BuildCityModels(city);
        TraceLog(LOG_INFO, "[LOAD] ville : plan %.0f ms, maillages %.0f ms", (t1 - t0) * 1000.0, (GetTime() - t1) * 1000.0);
    };

    auto resetSession = [&]() {
        resultsSaved = false;
        endTimer = rebuildDelay = carSendAccum = scoreSendAccum = accumulator = 0.0f;
        latchedFire1 = latchedFire2 = latchedFlares = latchedNitro = latchedReset = false;
        renderer.ResetCamera();
    };

    // Sculpts every car before the first picture: no hitch once the match is running
    auto buildCars = [&]() {
        const double t0 = GetTime();
        for (const auto& c : dm.GetCars()) vehicles.GetCar(c.archetype, c.look);
        TraceLog(LOG_INFO, "[LOAD] %d voitures en %.0f ms", static_cast<int>(dm.GetCars().size()), (GetTime() - t0) * 1000.0);
    };

    auto startMatch = [&](bool background) {
        dmSettings = settings;
        dmSettings.dmMatchSeed = devRun ? 0u : static_cast<uint32_t>(GetRandomValue(1, 0x7FFFFFF)); // New rivals every match
        spectate   = background;
        ensureCityBuilt(dmSettings);
        dm.SetupMatch(city, dmSettings, background);
        buildCars();
        resetSession();
    };

    auto goTo = [&](AppState next) {
        appState = next;
        ui.ResetSelection();
    };

    // Back to a menu: the AI match restarts behind it, unless it is already running
    auto goToMenu = [&](AppState next) {
        if (!spectate) startMatch(true);
        goTo(next);
    };

    auto startMatchMp = [&](const NetRaceConfig& cfg, int localSlot) {
        dmSettings = settings;
        dmSettings.dmFormat           = cfg.dmFormat;
        dmSettings.dmTimeLimitSec     = cfg.dmTimeLimitSec;
        dmSettings.dmKillLimit        = cfg.dmKillLimit;
        dmSettings.dmBotCount         = cfg.dmBotCount;
        dmSettings.dmCitySeed         = cfg.dmCitySeed;
        dmSettings.dmCity             = cfg.dmCity;
        dmSettings.dmAmbiance         = cfg.dmAmbiance;
        dmSettings.dmFunctionalDamage = cfg.dmFunctionalDamage;
        dmSettings.difficulty         = cfg.difficulty;
        spectate = false;
        ensureCityBuilt(dmSettings);
        dm.SetupMultiplayerMatch(city, dmSettings, localSlot, net.GetPlayers(), net.IsHost());
        const auto& lobby = net.GetPlayers();
        for (int i = 0; i < 8; ++i) humanSlot[i] = (i < static_cast<int>(lobby.size()) && lobby[i].connected);
        buildCars();
        resetSession();
        goTo(AppState::Racing);
    };

    // Network in, fixed-step simulation (120 Hz), network out. Also runs while paused in multiplayer
    auto stepMatch = [&](float frameDt, const ControlInput& ctrl) {
        const bool online = dm.IsMultiplayer() && net.IsOnlineActive();
        if (online) {
            net.ConsumeCarPackets(netCars);
            for (const auto& cp : netCars) dm.ApplyRemoteCarPacket(cp);
            net.ConsumeDmFirePackets(netFires);
            for (const auto& f : netFires) dm.ApplyRemoteDmFire(f, city);
            if (net.IsHost()) {
                // A player who left the match is replaced by a bot
                const auto& lobby = net.GetPlayers();
                for (int i = 0; i < 8 && i < static_cast<int>(lobby.size()); ++i) {
                    if (humanSlot[i] && !lobby[i].connected) {
                        humanSlot[i] = false;
                        dm.ConvertToBot(i);
                    }
                }
            } else {
                net.ConsumeDmEventPackets(netEvents);
                for (const auto& ev : netEvents) dm.ApplyHostDmEvent(ev, city);
                NetDmScoreSyncPacket sync{};
                if (net.ConsumeDmScoreSync(sync)) dm.ApplyHostDmScoreSync(sync);
                net.ConsumeDmPeds(netPeds);
                for (const auto& p : netPeds) dm.ApplyPedPacket(p);
                NetDmTrafficPacket traffic{};
                if (net.ConsumeDmTraffic(traffic)) dm.ApplyTrafficPacket(traffic);
            }
        }

        latchedFire1  = latchedFire1  || ctrl.firePrimary;
        latchedNitro  = latchedNitro  || ctrl.nitro;
        latchedFire2  = latchedFire2  || ctrl.fireSecondary;
        latchedFlares = latchedFlares || ctrl.useFlares;
        latchedReset  = latchedReset  || ctrl.resetCar;
        accumulator += frameDt;
        while (accumulator >= kPhysics.fixedDt) {
            ControlInput stepCtrl  = ctrl;
            stepCtrl.firePrimary   = ctrl.firePrimary || latchedFire1;
            stepCtrl.nitro         = ctrl.nitro || latchedNitro;
            stepCtrl.fireSecondary = latchedFire2;
            stepCtrl.useFlares     = latchedFlares;
            stepCtrl.resetCar      = latchedReset;
            latchedFire1 = latchedFire2 = latchedFlares = latchedNitro = latchedReset = false;
            dm.Step(kPhysics.fixedDt, city, stepCtrl, dmSettings);
            accumulator -= kPhysics.fixedDt;
        }
        if (!online) return;

        netFires.clear();
        dm.ConsumeOutgoingDmFires(netFires);
        for (const auto& f : netFires) net.SendDmFire(f);
        netEvents.clear();
        dm.ConsumeOutgoingDmEvents(netEvents);
        if (net.IsHost()) {
            for (const auto& ev : netEvents) net.HostBroadcastDmEvent(ev);
        }
        carSendAccum += frameDt;
        if (carSendAccum >= 1.0f / kNet.sendRateHz) {
            carSendAccum = 0.0f;
            if (net.IsHost()) {
                netCars.clear();
                for (int i = 0; i < static_cast<int>(dm.GetCars().size()); ++i) netCars.push_back(dm.BuildCarPacket(i));
                net.HostBroadcastCarStates(netCars);
                for (int k = 0; k < 2; ++k) net.HostBroadcastDmPeds(dm.BuildPedPacket());
            } else {
                net.SendLocalCarState(dm.BuildCarPacket(dm.GetLocalPlayerIndex()));
            }
        }
        if (net.IsHost()) {
            scoreSendAccum += frameDt;
            if (scoreSendAccum >= 0.2f) { // 5 Hz
                scoreSendAccum = 0.0f;
                net.HostBroadcastDmScoreSync(dm.BuildDmScoreSync());
                net.HostBroadcastDmTraffic(dm.BuildTrafficPacket());
            }
        }
    };

    // --- Smoke test and screenshots: imposed screens
    int    stage = 0, stageFrames = 0;
    double stageStart = 0.0;
    auto beginStage = [&](int index) {
        const RenderStage& rs = kRenderStages[index];
        settings.dmCity             = rs.city;
        settings.dmAmbiance         = rs.ambiance;
        settings.dmBotCount         = 12;
        ApplyGraphicsLevel(settings, rs.level);
        settings.visualQuality      = rs.quality;
        settings.celShading         = rs.cel;
        settings.inkOutlines        = rs.ink;
        settings.postProcessing     = rs.post;
        settings.chaseRearviewMirror = rs.mirror;
        settings.antialiasing       = rs.aa;
        camMode = settings.cameraMode = rs.cam;
        startMatch(true);
        goTo(rs.state);
        stageFrames = 0;
        stageStart  = GetTime();
    };
    float shotClock = 0.0f;
    bool  measureAsked = !devRun && !persistence.HasSettings(); // First launch

    if (smokeTest) {
        beginStage(0);
    } else if (shotMode) {
        if (opt.screen == "lobby") net.CreateLanLobby(settings, 27063);
        camMode = settings.cameraMode = static_cast<game::CameraMode>(std::clamp(opt.cam, 0, kCameraModeCount - 1));
        startMatch(true);
        const std::string& sc = opt.screen;
        goTo(sc == "menu" || sc == "options" ? AppState::Menu : sc == "setup" ? AppState::DeathmatchMenu
           : sc == "multi" ? AppState::MultiplayerMenu : sc == "browser" ? AppState::ServerBrowser : sc == "lobby" ? AppState::Lobby
           : sc == "pause" ? AppState::Paused : sc == "results" ? AppState::Results : AppState::Racing);
        if (sc == "options") ui.OpenOptions(opt.cam);
    } else if (opt.startMatch) {
        startMatch(false);
        goTo(AppState::Racing);
    } else {
        startMatch(true);
    }

    // Finds the highest graphics level this PC holds with some margin: a short run of each one, from the best down
    auto measureGraphics = [&]() {
        measureAsked = false;
        ClearWindowState(FLAG_VSYNC_HINT);
        SetTargetFPS(0);
        const int    hz     = std::max(30, GetMonitorRefreshRate(GetCurrentMonitor()));
        const float  target = static_cast<float>(std::min({ settings.fpsLimit > 0 ? settings.fpsLimit : hz, hz, 120 }));
        const float  budget = 0.70f / target;
        Settings     tryOut = settings;
        const bool   step   = appState != AppState::Paused;
        renderer.SetAutoScale(100);
        int best = 0;
        for (int level = kGraphicsLevelCount - 1; level >= 0; --level) {
            ApplyGraphicsLevel(tryOut, level);
            best = level;
            if (level == 0) break;
            double t0 = GetTime();
            int    n  = 0;
            for (int f = 0; f < 200 && !WindowShouldClose(); ++f) {
                if (f == 14) { t0 = GetTime(); n = 0; } // The first frames prepare the shadows and the reflections
                if (f >= 14 && (n >= 45 || GetTime() - t0 > 0.8)) break;
                if (step) stepMatch(1.0f / 60.0f, ControlInput{});
                renderer.UpdateDeathmatchCamera(1.0f / 60.0f, dm, city, vehicles, camMode, step, false);
                BeginDrawing();
                ClearBackground(BLACK);
                renderer.DrawDeathmatchWorld(dm, city, vehicles, tryOut, camMode, step);
                ui.ShowNotice("ESSAI DES REGLAGES GRAPHIQUES...", 1.0f);
                ui.DrawNotice();
                EndDrawing();
                ++n;
            }
            const float mean = static_cast<float>((GetTime() - t0) / std::max(1, n));
            TraceLog(LOG_INFO, "[GRAPHICS] %s : %.1f ms (limite %.1f ms)", kGraphicsPresets[level].name, mean * 1000.0f, budget * 1000.0f);
            if (mean <= budget) break;
        }
        ApplyGraphicsLevel(settings, best);
        settingsChanged();
        accumulator = 0.0f;
        ui.ShowNotice(std::string("REGLAGE GRAPHIQUE CONSEILLE : ") + kGraphicsPresets[best].name + "  (modifiable dans les options)", 6.0f);
    };
    AutoScale autoScale;
    bool demoDone = false;

    FramePacer pacer;
    int liveFrames = 0;
    while (!WindowShouldClose() && !shouldQuit) {
        if (!devRun && ++liveFrames == 180) Updater::Cleanup(); // This version runs: the previous one is no longer needed
        if (updateNotice && updater.GetState() != UpdateState::Checking) { // The answer came too late
            updateNotice = false;
            if (updater.GetState() == UpdateState::Available) ui.ShowNotice("VERSION " + updater.GetOnlineVersion() + " DISPONIBLE : RELANCEZ LE JEU", 8.0f);
        }
        float frameDt = std::min(pacer.Smooth(GetFrameTime()), kPhysics.maxFrameDt);
        if (frameDt <= 0.0f || shotMode) frameDt = 1.0f / 60.0f;

        const float speedNorm = std::clamp(std::fabs(dm.GetPlayer().forwardSpeed) / 80.0f, 0.0f, 1.0f);
        input.Update(frameDt, speedNorm, settings);
        const ControlInput ctrl = devRun ? ControlInput{} : input.Get();

        if (ctrl.fullscreenKey && !ui.IsRebindingKey()) {
            settings.fullscreen = !settings.fullscreen;
            applyFullscreen(settings.fullscreen);
            saveSettings();
        }
        ui.UpdateMusicToast(frameDt);
        if (measureAsked) measureGraphics();
        if (ctrl.nextMusicTrack && !ui.IsRebindingKey() && appState != AppState::MultiplayerMenu) nextMusicTrack();

        // Multiplayer session: Epic tick, UDP / P2P packets and lobby events
        if (kMultiplayerEnabled && !devRun) {
            net.Update(frameDt);
            std::string reason;
            if (net.ConsumeDisconnectedEvent(reason)) goToMenu(AppState::MultiplayerMenu);
            if (net.ConsumeReturnToLobbyEvent())      goToMenu(AppState::Lobby);
            NetRaceConfig cfg{};
            int slot = 0;
            if (net.ConsumeRaceStartedEvent(cfg, slot)) {
                audio.PlayMenuConfirm();
                startMatchMp(cfg, slot);
            }
        }

        bool clickSfx = false;
        bool frozen   = false; // Solo pause
        ControlInput carCtrl{};

        switch (appState) {
            case AppState::Menu:
                switch (ui.UpdateMainMenu(ctrl, settings, clickSfx)) {
                    case MenuAction::OpenDeathmatch:
                        audio.PlayMenuConfirm();
                        goTo(AppState::DeathmatchMenu);
                        break;
                    case MenuAction::OpenMultiplayer:
                        audio.PlayMenuConfirm();
                        net.EnsureEosInitialized(settings.playerName);
                        goTo(AppState::MultiplayerMenu);
                        break;
                    case MenuAction::SettingsChanged: settingsChanged(); break;
                    case MenuAction::MeasureGraphics: measureAsked = true; break;
                    case MenuAction::NextMusicTrack:  nextMusicTrack();  break;
                    case MenuAction::ToggleFullscreen:
                        applyFullscreen(settings.fullscreen);
                        saveSettings();
                        break;
                    case MenuAction::QuitApp: shouldQuit = true; break;
                    default: break;
                }
                break;

            case AppState::DeathmatchMenu: {
                const MenuAction act = ui.UpdateDeathmatchMenu(ctrl, settings, clickSfx);
                if (act == MenuAction::StartDeathmatch) {
                    audio.PlayMenuConfirm();
                    saveSettings();
                    startMatch(false);
                    goTo(AppState::Racing);
                } else if (act == MenuAction::ReturnToMenu) {
                    saveSettings();
                    goTo(AppState::Menu);
                } else if (act == MenuAction::DmCityChanged) {
                    rebuildDelay = 0.35f; // Rebuilt once the player stops scrolling through the seeds
                } else if (act == MenuAction::SettingsChanged) {
                    saveSettings();
                }
                break;
            }

            case AppState::Racing:
                carCtrl = ctrl;
                if (ctrl.pausePressed && !dm.IsMatchOver()) {
                    goTo(AppState::Paused);
                    clickSfx = true;
                }
                if (ctrl.toggleCamera) {
                    camMode = settings.cameraMode = static_cast<game::CameraMode>((static_cast<int>(camMode) + 1) % kCameraModeCount);
                    saveSettings();
                    clickSfx = true;
                }
                if (ctrl.quickChatKey >= 1 && ctrl.quickChatKey <= 4 && dm.IsMultiplayer() && net.IsOnlineActive()) {
                    clickSfx = net.SendQuickChat(static_cast<uint8_t>(ctrl.quickChatKey - 1), settings.playerName) || clickSfx;
                }
                if (dm.IsMatchOver() && !spectate) {
                    endTimer += frameDt;
                    if (endTimer >= kDM.endDelaySec) { // Leaves time for the last explosion and the final score sync
                        if (!resultsSaved) {
                            const DmCar& me = dm.GetPlayer();
                            int won = 0;
                            for (const auto& aw : dm.GetAwards()) won += aw.playerWon ? 1 : 0;
                            ApplyDeathmatchToProfile(profile, me.rank, me.kills, me.assists, me.buildingsCollapsed, won);
                            persistence.SaveProfile(profile);
                        }
                        resultsSaved = true;
                        goTo(AppState::Results);
                    }
                }
                break;

            case AppState::Paused: {
                const bool mp = dm.IsMultiplayer();
                frozen = !mp;
                switch (ui.UpdatePauseMenu(ctrl, settings, camMode, clickSfx, mp)) {
                    case MenuAction::ResumeRace:
                        audio.PlayMenuConfirm();
                        appState = AppState::Racing;
                        break;
                    case MenuAction::RestartRace:
                        if (mp) break;
                        audio.PlayMenuConfirm();
                        startMatch(false);
                        goTo(AppState::Racing);
                        break;
                    case MenuAction::SettingsChanged: settingsChanged(); break;
                    case MenuAction::MeasureGraphics: measureAsked = true; break;
                    case MenuAction::NextMusicTrack:  nextMusicTrack();  break;
                    case MenuAction::ReturnToMenu:
                        if (mp) net.LeaveLobby();
                        clickSfx = true;
                        goToMenu(AppState::Menu);
                        break;
                    default: break;
                }
                break;
            }

            case AppState::Results:
                switch (ui.UpdateDeathmatchResults(ctrl, clickSfx, dm.IsMultiplayer(), net.IsHost())) {
                    case MenuAction::RestartRace:
                        audio.PlayMenuConfirm();
                        startMatch(false);
                        goTo(AppState::Racing);
                        break;
                    case MenuAction::ReturnToMenu: goToMenu(AppState::Menu); break;
                    case MenuAction::MpReturnToLobby:
                        audio.PlayMenuConfirm();
                        net.HostReturnToLobby();
                        goToMenu(AppState::Lobby);
                        break;
                    case MenuAction::MpLeaveLobby:
                        net.LeaveLobby();
                        goToMenu(AppState::MultiplayerMenu);
                        break;
                    default: break;
                }
                break;

            case AppState::MultiplayerMenu: {
                const MenuAction act = ui.UpdateMultiplayerMenu(ctrl, settings, net, clickSfx);
                bool entered = false;
                switch (act) {
                    case MenuAction::MpOpenBrowser:
                        audio.PlayMenuConfirm();
                        net.EnsureEosInitialized(settings.playerName);
                        net.StartServerBrowse();
                        goTo(AppState::ServerBrowser);
                        break;
                    case MenuAction::MpRetryEos:
                        clickSfx = true;
                        net.RetryEosLogin(settings.playerName);
                        break;
                    case MenuAction::MpCreateOnline:
                    case MenuAction::MpCreateLan:
                        saveSettings();
                        lobbyReady = true;
                        entered = (act == MenuAction::MpCreateLan) ? net.CreateLanLobby(settings) : net.CreateOnlineLobby(settings);
                        break;
                    case MenuAction::MpJoinLan:
                        saveSettings();
                        lobbyReady = false;
                        entered = net.JoinLanLobby(ui.GetLanIpInput(), settings);
                        break;
                    case MenuAction::NextMusicTrack: nextMusicTrack(); break;
                    case MenuAction::ReturnToMenu:
                        saveSettings();
                        goTo(AppState::Menu);
                        break;
                    default: break;
                }
                if (entered) {
                    audio.PlayMenuConfirm();
                    goTo(AppState::Lobby);
                }
                break;
            }

            case AppState::ServerBrowser: {
                const MenuAction act = ui.UpdateServerBrowser(ctrl, net, clickSfx);
                if (act == MenuAction::MpBrowserRefresh) {
                    net.RefreshServerList();
                } else if (act == MenuAction::MpBrowserJoin) {
                    const auto& servers = net.GetDiscoveredServers();
                    const int idx = ui.GetBrowserSelectedIdx();
                    if (idx >= 0 && idx < static_cast<int>(servers.size())) {
                        const NetServerEntry srv = servers[idx];
                        saveSettings();
                        lobbyReady = false;
                        bool ok = false;
                        if (srv.backend == NetBackend::EosP2P) {
                            ok = net.JoinOnlineLobby(srv.address, settings);
                        } else {
                            net.StopServerBrowse();
                            std::snprintf(settings.lastLanIp, sizeof(settings.lastLanIp), "%s", srv.address.c_str());
                            ok = net.JoinLanLobby(srv.address, settings, srv.port);
                        }
                        if (ok) audio.PlayMenuConfirm();
                        goTo(ok ? AppState::Lobby : AppState::MultiplayerMenu);
                    }
                } else if (act == MenuAction::ReturnToMenu) {
                    net.StopServerBrowse();
                    goTo(AppState::MultiplayerMenu);
                }
                break;
            }

            case AppState::Lobby: {
                if (net.GetState() == NetConnState::Error) { // Creation or join failed: the menu shows the message
                    goTo(AppState::MultiplayerMenu);
                    break;
                }
                const MenuAction act = ui.UpdateLobbyMenu(ctrl, settings, net, clickSfx);
                if (ctrl.quickChatKey >= 1 && ctrl.quickChatKey <= 4 && net.IsOnlineActive()) {
                    clickSfx = net.SendQuickChat(static_cast<uint8_t>(ctrl.quickChatKey - 1), settings.playerName) || clickSfx;
                }
                const int  mySlot = net.GetLocalSlot();
                const auto sendMyState = [&]() {
                    net.SetLocalLobbyState(lobbyReady, settings.dmVehicleArchetype, settings.FullLook(), settings.playerName);
                };
                lobbyVehicleSyncTimer = std::max(0.0f, lobbyVehicleSyncTimer - frameDt);
                if (mySlot >= 0 && mySlot < static_cast<int>(net.GetPlayers().size()) && lobbyVehicleSyncTimer <= 0.0f &&
                    (net.GetPlayers()[mySlot].vehicle != settings.dmVehicleArchetype || ((net.GetPlayers()[mySlot].look ^ settings.FullLook()) & kLookSpikes) != 0)) {
                    lobbyVehicleSyncTimer = 0.4f;
                    sendMyState();
                }
                switch (act) {
                    case MenuAction::MpStartRace:
                        if (!net.IsHost()) break;
                        saveSettings();
                        net.SetHostRaceConfig(settings);
                        if (net.HostStartRace(static_cast<uint32_t>(GetTime() * 100000.0) ^ 0xA511E9B3u)) {
                            audio.PlayMenuConfirm();
                            startMatchMp(net.GetRaceConfig(), net.GetLocalSlot());
                        }
                        break;
                    case MenuAction::MpToggleReady:
                        lobbyReady = !lobbyReady;
                        sendMyState();
                        break;
                    case MenuAction::MpLocalVehicleChanged:
                        saveSettings();
                        sendMyState();
                        break;
                    case MenuAction::MpHostSettingsChanged:
                        saveSettings();
                        net.SetHostRaceConfig(settings);
                        break;
                    case MenuAction::MpLeaveLobby:
                        net.LeaveLobby();
                        goTo(AppState::MultiplayerMenu);
                        break;
                    default: break;
                }
                break;
            }
        }
        if (clickSfx) audio.PlayMenuClick();

        // Match behind the menus: follows the chosen city and restarts when it ends
        if (spectate && !devRun) {
            if (rebuildDelay > 0.0f) {
                rebuildDelay -= frameDt;
                if (rebuildDelay <= 0.0f) startMatch(true);
            } else if (dm.IsMatchOver()) {
                startMatch(true);
            }
        }

        const bool inMatch    = (appState == AppState::Racing || appState == AppState::Paused);
        const bool background = !inMatch;
        if (!frozen) {
            if (opt.weapon > 0 && devRun && (opt.demo < 7 || shotClock < 1.0f)) {
                dm.GiveWeaponForTest(static_cast<DmWeaponKind>(opt.weapon % 7), 4); // 7 = repair
            }
            if (opt.demo >= 6 && devRun) { // Staged shots and abilities: 7 = fires, 8 = blade, 9 = harpoon, 10 = bulldozer, 11 = cannon on a facade
                static float next = 0.0f;
                carCtrl = ControlInput{};
                if (opt.demo == 7) { carCtrl.throttle = 0.4f; carCtrl.fireSecondary = shotClock > 1.4f && shotClock > next; if (carCtrl.fireSecondary) next = shotClock + 0.9f; }
                if (opt.demo >= 8 && opt.demo <= 10) carCtrl.nitro = shotClock > 1.0f;
                if (opt.demo == 11) carCtrl.firePrimary = shotClock > 0.5f;
                static bool staged = false;
                if (!staged && shotClock > 0.9f) { staged = true; dm.StageForTest(opt.demo, city); }
            }
            stepMatch(frameDt, carCtrl);
        }
        // During the fight the mouse belongs to the game: it cannot leave the window, so a click never lands on another one
        const bool grab = !devRun && appState == AppState::Racing && !spectate && !dm.IsMatchOver() && IsWindowFocused() && !IsWindowMinimized();
        if (grab != IsCursorHidden()) { if (grab) DisableCursor(); else EnableCursor(); }
        // Automatic definition: only judged during a match, on the real rhythm of the screen
        if (!devRun && inMatch && !frozen && IsWindowFocused()) {
            const int hz = std::max(30, GetMonitorRefreshRate(GetCurrentMonitor()));
            autoScale.Update(GetFrameTime(), static_cast<float>(settings.fpsLimit > 0 ? std::min(hz, settings.fpsLimit) : hz), settings.autoScale);
        }
        renderer.SetAutoScale(devRun || !settings.autoScale ? 100 : autoScale.Percent());
        if (devRun && (opt.sky >= 0.0f || opt.blackout >= 0.0f)) dm.SetSkyForTest(std::max(0.0f, opt.sky), std::max(0.0f, opt.blackout));
        dm.BeginSmoothView(accumulator / kPhysics.fixedDt);
        if (!frozen) {
            renderer.UpdateDeathmatchCamera(frameDt, dm, city, vehicles, camMode, background,
                                            appState == AppState::Racing && ctrl.lookBack);
            if (!ctrl.lookBack) {
                const Camera3D& cam = renderer.GetCamera();
                dm.SetPlayerView(cam.position, cam.target, cam.fovy, static_cast<float>(GetScreenWidth()) / static_cast<float>(std::max(1, GetScreenHeight())));
            }
        }
        if (opt.hasView) {
            if (opt.planView) renderer.OverrideCamera(city.ToWorld(opt.view[0], opt.view[2], opt.view[1]), city.ToWorld(opt.view[3], opt.view[5], opt.view[4]));
            else renderer.OverrideCamera({ opt.view[0], opt.view[1], opt.view[2] }, { opt.view[3], opt.view[4], opt.view[5] });
        }
        if (opt.demo > 0 && !opt.hasView) { // Staged events, seen by a camera that follows them
            static int target = 0;
            if (!demoDone && opt.demo == 1) {
                const auto& bs = city.GetBuildings();
                target = (opt.look > 0 ? opt.look : 60) % static_cast<int>(bs.size());
                while (bs[static_cast<size_t>(target)].height < 30.0f) target = (target + 1) % static_cast<int>(bs.size());
            }
            if (!demoDone && shotClock > 0.6f) {
                demoDone = true;
                if (opt.demo == 1)      city.StartCollapse(target, -1, { 0.8f, 0.6f }, 0);
                else if (opt.demo == 2) dm.DropCraneForTest(0, 1, city);
                else if (opt.demo == 3) dm.SpawnTankerForTest(city);
                else if (opt.demo == 4) for (int k = 0; k < 8; ++k) dm.ImpaleForTest(k, dm.GetLocalPlayerIndex());
            }
            const CityBuilding& b = city.GetBuildings()[static_cast<size_t>(target)];
            const DmCar& me = dm.GetPlayer();
            const Vector3 f = me.GetForward();
            if (opt.demo == 1) renderer.OverrideCamera({ b.center.x + (opt.cam ? 75.0f : 50.0f), b.center.y + (opt.cam ? 46.0f : 4.0f), b.center.z + (opt.cam ? 60.0f : 52.0f) }, { b.center.x + 14.0f, b.center.y + 14.0f, b.center.z });
            if (opt.demo == 2 && !dm.GetBalls().empty()) {
                const CityCrane& c = city.GetCranes()[0];
                renderer.OverrideCamera(city.ToWorld(c.plan.x + (c.alongU ? -34.0f : 5.0f), c.plan.y + (c.alongU ? 5.0f : -34.0f), 4.0f), { dm.GetBalls()[0].pos.x, dm.GetBalls()[0].pos.y + 5.0f, dm.GetBalls()[0].pos.z });
            }
            if (opt.demo == 3 && dm.IsTankerActive()) renderer.OverrideCamera(Vector3Add(dm.GetTankerPos(), { 9.0f, 5.0f, 9.0f }), Vector3Add(dm.GetTankerPos(), { 0.0f, 1.8f, 0.0f }));
            if (opt.demo == 4) renderer.OverrideCamera({ me.pos.x + f.x * 7.5f + f.z * 3.5f, me.pos.y + 2.4f, me.pos.z + f.z * 7.5f - f.x * 3.5f }, { me.pos.x + f.x * 2.0f, me.pos.y + 0.9f, me.pos.z + f.z * 2.0f });
            if (opt.demo >= 6) {
                const float back = opt.cam == 1 ? -6.5f : 6.2f, side = opt.cam == 2 ? 0.6f : 3.6f;
                renderer.OverrideCamera({ me.pos.x - f.x * back + f.z * side, me.pos.y + 3.0f, me.pos.z - f.z * back - f.x * side }, { me.pos.x + f.x * (opt.demo > 6 ? 6.0f : 0.0f), me.pos.y + 1.2f, me.pos.z + f.z * (opt.demo > 6 ? 6.0f : 0.0f) });
            }
            if (opt.demo == 11 && opt.look > 0) renderer.OverrideCamera({ me.pos.x - f.x * 18.0f + f.z * 22.0f, me.pos.y + 20.0f, me.pos.z - f.z * 18.0f - f.x * 22.0f }, { me.pos.x + f.x * 26.0f, me.pos.y + 15.0f, me.pos.z + f.z * 26.0f });
            if (opt.demo == 5) {
                const DmPedestrian& p = dm.GetPeds()[static_cast<size_t>(opt.weapon > 0 ? opt.weapon : 0)];
                renderer.OverrideCamera({ p.pos.x + 3.5f * std::sin(p.yaw + 0.5f), p.pos.y + 1.9f, p.pos.z + 3.5f * std::cos(p.yaw + 0.5f) }, { p.pos.x, p.pos.y + 1.1f, p.pos.z });
            }
            dm.SetPlayerView(renderer.GetCamera().position, renderer.GetCamera().target, renderer.GetCamera().fovy, 1.777f); // Effects are made around the camera
        }
        audio.UpdateDeathmatch(dm, renderer.GetCamera(), settings, musicContext(), frameDt, inMatch, appState == AppState::Paused);

        // --- Draw
        BeginDrawing();
        if (IsWindowMinimized() || GetScreenWidth() <= 0 || GetScreenHeight() <= 0) {
            EndDrawing();
            dm.EndSmoothView();
            continue;
        }
        ClearBackground(BLACK);
        renderer.DrawDeathmatchWorld(dm, city, vehicles, settings, camMode, background);
        if (appState == AppState::DeathmatchMenu) renderer.DrawGarage(vehicles, settings.dmVehicleArchetype, settings.FullLook(), static_cast<float>(GetTime()));
        switch (appState) {
            case AppState::Menu:            ui.DrawMainMenu(settings, profile); break;
            case AppState::DeathmatchMenu:  ui.DrawDeathmatchMenu(settings, input.IsGamepadConnected(), renderer.GetGarageTexture()); break;
            case AppState::MultiplayerMenu: ui.DrawMultiplayerMenu(settings, net); break;
            case AppState::ServerBrowser:   ui.DrawServerBrowser(net); break;
            case AppState::Lobby:           ui.DrawLobbyMenu(settings, net); break;
            case AppState::Results:         ui.DrawDeathmatchResults(dm, profile, net.IsHost()); break;
            case AppState::Racing:
            case AppState::Paused: {
                if ((opt.hasView || opt.demo > 0) && opt.screen == "none") break;
                Settings hudSet = settings;
                hudSet.dmFunctionalDamage = dmSettings.dmFunctionalDamage;
                ui.DrawDeathmatchHUD(dm, city, hudSet, renderer.GetCamera(), input.IsGamepadConnected(),
                                     renderer.GetMirrorTexture(), dm.IsMultiplayer() ? &net : nullptr);
                if (appState == AppState::Paused) ui.DrawPauseMenu(settings, camMode, dm.IsMultiplayer());
                break;
            }
        }
        // Match to scores: a short fade hides the change of camera
        if (appState != AppState::Results) resultsClock = 0.0f;
        else resultsClock += frameDt;
        const float veil = shotMode ? 0.0f : (appState == AppState::Results ? 1.0f - resultsClock / kDM.endFadeSec
                         : (appState == AppState::Racing && !spectate && dm.IsMatchOver() ? 1.0f - (kDM.endDelaySec - endTimer) / kDM.endFadeSec : 0.0f));
        if (veil > 0.0f) DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, std::min(1.0f, veil)));
        ui.DrawMusicToast();
        ui.DrawNotice();
        if (settings.showFps && background) ui.DrawFpsCounter(settings);

        if (shotMode) {
            shotClock += frameDt;
            if (shotClock >= opt.shotAt) {
                rlDrawRenderBatchActive();
                Image img = LoadImageFromScreen();
                if (!ExportImage(img, opt.shotFile.c_str())) exitCode = 20;
                UnloadImage(img);
                shouldQuit = true;
            }
        }
        EndDrawing();
        dm.EndSmoothView();

        if (smokeTest && stageFrames == kRenderStageWarmup) stageStart = GetTime();
        if (smokeTest && ++stageFrames >= kRenderStageFrames) {
            TraceLog(LOG_INFO, "[RENDER-TEST] %s : %.0f FPS [OK]", kRenderStages[stage].name,
                     static_cast<double>(stageFrames - 1 - kRenderStageWarmup) / std::max(0.001, GetTime() - stageStart));
            if (++stage >= kRenderStageCount) break;
            beginStage(stage);
        }
    }

    net.Shutdown();
    audio.Shutdown();
    renderer.Shutdown();
    vehicles.Unload();
    city.Unload();
    CloseWindow();
    return exitCode;
}
