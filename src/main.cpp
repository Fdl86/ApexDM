#include "loading.h"
#include "realism.h"
#include "city_buildings.h"
#include <cmath>
#include "frame_pacer.h"
#include "audio.h"
#include "city_arena.h"
#include "autoscale.h"
#include "benchmark.h"
#include "config.h"
#include "deathmatch.h"
#include "deathmatch_tests.h"
#include "hud.h"
#include "input.h"
#include "music.h"
#include "net.h"
#include "persistence.h"
#include "prepare.h"
#include "profile.h"
#include "renderer.h"
#include "screen_blood.h"
#include "hitch.h"
#include "blackbox.h"
#include "update.h"
#include "vehicles.h"

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <algorithm>
#include <atomic>
#include <future>
#include <chrono>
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
//   --city N | --seed N | --ambiance N | --car N | --look N | --body N | --paint N | --horn N | --killfx N | --accessory N | --country N | --bots N | --quality standard|realistic   (this run only)
//   --dm-test               combat, city, AI and network checks without any window
//   --smoke-test            same checks + shaders, saves, music and rendering, then exits
//   --benchmark             measures every graphics level in the three cities, writes mesure_fps.txt, then exits
//   --prepare N             given by the game to its invisible second at the first launch (see prepare.h)
//   --version               prints the version and exits
//   --no-update             does not look for a newer release   (--updated: same, given by the updater to the new game)
//   --update-test URL       looks for the release on a web server of this PC (http://127.0.0.1:port/)
//   --eos-check | --eos-clean   Epic sign-in test | deletion of the anonymous Epic DeviceID
//   --shot file.png         renders a few seconds and saves one picture, then exits (development)
//       --screen menu|options|setup|multi|browser|lobby|hud|pause|results   --at seconds   --cam 0..3
//       --level 0..4 (graphics level)   --demo 1..5 (collapse, wrecking ball, tanker, spikes, walker: staged, with its own camera)
//       --view x,y,z,tx,ty,tz (fixed camera)   --size WxH   --weapon 1..11 (always loaded)
struct Options {
    bool        smokeTest  = false;
    bool        startMatch = false;
    bool        benchmark  = false;
    int         prepare    = 0;     // Process of the visible game
    bool        plain      = true;  // Nothing asked on the command line
    float       warp = 0.0f; // Shots: seconds simulated without drawing, right after the staged event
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
    int         body       = -1; // Silhouette of the car, 0..3
    int         paint = -1, horn = -1, killFx = -1, accessory = -1, country = -1; // Locked or not
    int         weapon     = -1;
    int         voice      = 0;     // Voice screens without any online game
    int         bots       = -1;
    int         quality    = -1;
    int         level      = -1;  // Graphics level 0..4
    bool        mirror = false, cel = false; // Rear mirror, drawn style
    int         demo       = 0;   // Staged event, see above
    bool        noUpdate   = false;
    std::string updateTest;        // Local web server standing for GitHub
    bool IsDevRun() const { return smokeTest || !shotFile.empty(); } // Never touches the player's saves
};

Options ParseOptions(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        o.plain = o.plain && (a == "--no-update" || a == "--updated");
        const char* v = (i + 1 < argc) ? argv[i + 1] : "";
        if      (a == "--smoke-test") o.smokeTest = true;
        else if (a == "--deathmatch") o.startMatch = true;
        else if (a == "--benchmark")  o.benchmark = o.noUpdate = true;
        else if (a == "--prepare")    { o.prepare = std::atoi(v); ++i; }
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
        else if (a == "--voice")      { o.voice = std::atoi(v); ++i; }
        else if (a == "--look")       { o.look = std::atoi(v); ++i; }
        else if (a == "--body")       { o.body = std::atoi(v); ++i; }
        else if (a == "--paint")      { o.paint = std::atoi(v); ++i; }
        else if (a == "--horn")       { o.horn = std::atoi(v); ++i; }
        else if (a == "--killfx")     { o.killFx = std::atoi(v); ++i; }
        else if (a == "--accessory")  { o.accessory = std::atoi(v); ++i; }
        else if (a == "--country")    { o.country = std::atoi(v); ++i; }
        else if (a == "--bots")       { o.bots = std::atoi(v); ++i; }
        else if (a == "--quality")    { o.quality = (std::strcmp(v, "standard") == 0) ? 0 : 1; ++i; }
        else if (a == "--level")      { o.level = std::atoi(v); ++i; }
        else if (a == "--warp")       { o.warp = static_cast<float>(std::atof(v)); ++i; }
        else if (a == "--demo")       { o.demo = std::atoi(v); ++i; }
        else if (a == "--size")       { std::sscanf(v, "%dx%d", &o.width, &o.height); ++i; }
        else if (a == "--mirror") o.mirror = true;
        else if (a == "--cel")    o.cel = true;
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
    host.SetVoiceTest(); guest.SetVoiceTest(); // Sound made here: the microphone and the speakers of the PC are not used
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
        if (ok) { // The host is silent, the guest says a note
            Settings vs;
            vs.voiceConsent = 1; vs.voiceMode = VoiceMode::PushToTalk;
            VoiceFrame fh, fg;
            fh.inMatch = fg.inMatch = true;
            int   phase = 0;
            float loudest = 0.0f;
            auto speak = [&](float seconds, auto done) {
                const auto t0 = std::chrono::steady_clock::now();
                double said = 0.0, before = 0.0;
                while (true) {
                    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    for (; said < t; said += 0.01) {
                        int16_t note[480];
                        for (int16_t& v : note) v = static_cast<int16_t>(9000.0 * std::sin(0.0576 * phase++));
                        guest.SendVoiceTest(note, 480);
                    }
                    const float dt = static_cast<float>(t - before);
                    before = t;
                    host.Update(dt); guest.Update(dt);
                    host.UpdateVoice(vs, fh, dt); guest.UpdateVoice(vs, fg, dt);
                    loudest = std::max(loudest, host.Voice().Level(1));
                    if (done()) return true;
                    if (t > seconds) return false;
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            };
            auto never = [] { return false; };
            auto heard = [&] { return host.Voice().Speaking(1); };
            bool voice = speak(20.0f, [&] { return host.GetVoiceState() == NetSession::VoiceState::On && guest.GetVoiceState() == NetSession::VoiceState::On && (host.VoiceFlagsOf(1) & VoiceFlagKill) && (guest.VoiceFlagsOf(0) & VoiceFlagKill); });
            report("Salon vocal Epic", voice, voice ? "" : TextFormat("(etat hote %d, invite %d)", static_cast<int>(host.GetVoiceState()), static_cast<int>(guest.GetVoiceState())));
            if (voice) {
                auto silent = [&](const char* what) {
                    speak(1.5f, never); loudest = 0.0f; speak(1.0f, never);
                    const bool quiet = loudest < 0.001f;
                    voice = voice && quiet;
                    report(what, quiet, TextFormat("(niveau %.3f)", loudest));
                };
                silent("Voix : muette sans la touche");
                fg.pushToTalk = true; fh.distance[1] = 10.0f;
                loudest = 0.0f;
                bool h = speak(5.0f, heard); speak(1.0f, never);
                voice = voice && h; report("Voix : entendue de pres", h, TextFormat("(niveau %.3f)", loudest));
                fh.distance[1] = 200.0f;
                silent("Voix : muette au loin");
                fg.pushToTalk = false;
                silent("Voix : muette avant un kill");
                const auto k0 = std::chrono::steady_clock::now();
                host.Voice().OnKill(0, 1); guest.Voice().OnKill(0, 1);
                loudest = 0.0f;
                h = speak(2.4f, heard);
                const double late = std::chrono::duration<double>(std::chrono::steady_clock::now() - k0).count();
                speak(2.5f, never);
                voice = voice && h; report("Voix : entendue de loin apres un kill", h, TextFormat("(niveau %.3f, apres %.2f s)", loudest, late));
                silent("Voix : muette apres 2,5 s");
                vs.voiceConsent = 2; fg.pushToTalk = true; fh.distance[1] = 5.0f;
                speak(1.0f, never);
                const bool out = host.GetVoiceState() == NetSession::VoiceState::None && guest.GetVoiceState() == NetSession::VoiceState::None && !guest.Voice().MicWanted();
                voice = voice && out; report("Voix : rien sans accord", out, "");
            }
            ok = ok && voice;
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
    ApplyGraphicsLevel(w, 2);
    w.garage[1].look = 65535; w.garage[1].body = 2; w.garage[1].paint = 13; w.garage[1].horn = 12; w.garage[1].killFx = 11; w.garage[1].accessory = 13; w.garage[1].country = 11; w.garage[1].spikes = false;
    w.garage[2].paint = 8;
    w.fpsTarget = 200; w.steadyImage = false; w.showBlood = false; w.autoUpdate = false;
    w.voiceMode = VoiceMode::Open; w.voiceConsent = 1; w.voiceOnKill = false; w.voiceVolume = 35; w.voiceSensitivity = 20;
    AssignBinding(w, static_cast<int>(GameAction::Handbrake), 0, KEY_H);
    AssignBinding(w, static_cast<int>(GameAction::Flares), 0, kMouseCode + MOUSE_BUTTON_MIDDLE);
    AssignBinding(w, static_cast<int>(GameAction::Nitro), 2, kPadCode + GAMEPAD_BUTTON_RIGHT_THUMB);
    p.SaveSettings(w);
    Settings r;
    p.LoadSettings(r);
    bool ok = r.musicVolume == 65 && r.musicMode == MusicMode::Manual && r.musicTrackIndex == 34 && r.dmCitySeed == 4321 && r.dmCity == DmCity::HongKong && r.dmAmbiance == DmAmbiance::Sunny
           && r.dmBotCount == 8 && r.antialiasing == AntiAliasing::MSAA && GetGraphicsLevel(r) == GraphicsLevel::Medium
           && r.fpsTarget == 200 && !r.steadyImage && !r.showBlood && !r.autoUpdate;
    for (int i = 0; i < kDmArchetypeCount; ++i) ok = ok && r.garage[i] == w.garage[i];
    ok = ok && CleanLook(w.garage[1].Full()) == w.garage[1].Full() && LookAccessory(CleanLook(kLookMask)) == 0 && LookCountry(CleanLook(kLookMask)) == 0 && LookPaint(CleanLook(kLookMask)) == 0;
    ok = ok && r.voiceMode == VoiceMode::Open && r.voiceConsent == 1 && !r.voiceOnKill && r.voiceVolume == 35 && r.voiceSensitivity == 20;
    for (int a = 0; a < kActionCount; ++a) for (int c = 0; c < 3; ++c) ok = ok && r.binds[a].Slot(c) == w.binds[a].Slot(c);
    // A file from before 3.6: same picture as before, and its three keys
    {
        std::ofstream old(dir / "config.ini", std::ios::trunc);
        old << "playerLook=333\nplayerPaint=4\nplayerSpikes=0\nshowBlood=0\nvisualQuality=1\nkeyCamera=75\nkeyHandbrake=70\nkeyReset=82\n";
    }
    Settings o;
    p.LoadSettings(o);
    ok = ok && o.voiceMode == VoiceMode::Off && o.voiceConsent == 0; // The voice always waits for an answer
    ok = ok && GetGraphicsLevel(o) == GraphicsLevel::Ultra && o.fpsTarget == 0 && o.showBlood && o.Bind(GameAction::Camera).key[0] == KEY_K
            && o.Bind(GameAction::Handbrake).key[0] == KEY_F && o.Bind(GameAction::Reset).key[0] == 0;
    for (const CarSetup& c : o.garage) ok = ok && c.look == 333 && c.paint == 4 && !c.spikes && c.body == 0; // One look for the three vehicles before 3.11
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
        ok = ok && o3.Bind(GameAction::Scores).key[0] == KEY_TAB && o3.Bind(GameAction::Horn).key[0] == KEY_H && o3.Bind(GameAction::Flares).key[0] == (taken ? 0 : KEY_F) && o3.Bind(GameAction::Camera).key[0] == (taken ? KEY_F : KEY_C);
    }

    PlayerProfile pw, pr;
    ApplyDeathmatchToProfile(pw, 1, 9, 2, 1, 1);
    p.SaveProfile(pw);
    p.LoadProfile(pr);
    ok = ok && pw.xp > 0 && pr.xp == pw.xp && pr.wins == 1 && pr.kills == 9 && pr.matches == 1;
    // Unlocks: a new pilot only has the free ones, a level and a challenge open one each, the choice falls back otherwise
    PlayerProfile young;
    Settings pick;
    CarSetup& mine = pick.garage[2];
    mine.paint = 6; mine.horn = 1; mine.killFx = 7; mine.accessory = 3;
    ok = ok && DropLockedPerks(pick, young) && mine.paint == 0 && mine.horn == 0 && mine.killFx == 0 && mine.accessory == 0;
    young.xp = GetXpForLevel(2) - 1;
    ApplyDeathmatchToProfile(young, 9, 0, 0, 25, 0, 10, 0, 0, 5);
    int won = 0;
    for (int i = 0; i < GetPerkTableSize(); ++i) won += (young.lastUnlocks >> i) & 1u;
    mine.paint = 6; mine.horn = 1; mine.killFx = 7;
    ok = ok && won == 4 && !DropLockedPerks(pick, young) && IsPerkUnlocked(PerkKind::Horn, 6, young) && !IsPerkUnlocked(PerkKind::Paint, 5, young);
    p.SaveProfile(young); p.LoadProfile(pr);
    ok = ok && pr.buildings == 25 && pr.rocketKills == 10 && pr.bestStreak == 5 && pr.ramKills == 0;
    { std::ofstream old(dir / "pilot.ini", std::ios::trunc); old << "xp=10035\nmatches=40\nwins=6\nkills=300\n"; } // 3.9.0 profile
    p.LoadProfile(pr);
    ok = ok && GetDriverLevel(pr.xp) == 10 && IsPerkUnlocked(PerkKind::Paint, 3, pr) && IsPerkUnlocked(PerkKind::Paint, 7, pr) && !IsPerkUnlocked(PerkKind::Paint, 5, pr);
    // Coming from before 3.11: the new rewards already earned are announced, the old ones are not
    ok = ok && !IsPerkNew(PerkKind::Paint, 3, pr) && IsPerkNew(PerkKind::Accessory, 1, pr) && IsPerkNew(PerkKind::Horn, 8, pr) && !IsPerkNew(PerkKind::Accessory, 3, pr);
    pr.seenPerks |= GetUnlockedPerks(pr);
    p.SaveProfile(pr);
    PlayerProfile seen;
    p.LoadProfile(seen);
    ok = ok && GetNewPerks(seen) == 0 && seen.seenPerks == pr.seenPerks;
    // Levels: the old curve up to 16, a steady one after, 40 at the most with everything the levels give
    ok = ok && GetXpForLevel(16) == 24375 && GetXpForLevel(20) == 36375 && GetXpForLevel(30) == 66375 && GetXpForLevel(40) == 96375 && GetDriverLevel(2000000) == kDriverLevelMax;
    for (int lv = 2; lv <= kDriverLevelMax; ++lv) {
        PlayerProfile at; at.xp = GetXpForLevel(lv);
        int given = 0;
        for (int i = 0; i < GetPerkTableSize(); ++i) given += GetPerkLevel(i) == lv ? 1 : 0;
        ok = ok && GetDriverLevel(at.xp) == lv && GetDriverLevel(at.xp - 1) == lv - 1 && given >= 1;
    }
    std::filesystem::remove_all(dir, ec);
    TraceLog(ok ? LOG_INFO : LOG_ERROR, "[SAVE-TEST] reglages et profil [%s]", ok ? "OK" : "FAIL");
    return ok;
}

// Every change of city in the solo menu draws another plan, the other lines leave it alone
bool TestCityMenu() {
    HudAndMenus menu;
    int changes = 0, same = 0, others = 0;
    for (int row = 0; row < 24; ++row) {
        const int rows[3] = { 0, row, 0 };
        menu.SetRows(rows);
        Settings s;
        for (int step = 0; step < 12; ++step) {
            const DmCity   city = s.dmCity;
            const uint32_t seed = s.dmCitySeed;
            ControlInput in{};
            in.menuRight = step < 6; in.menuLeft = !in.menuRight;
            bool click = false;
            menu.UpdateDeathmatchMenu(in, s, click);
            if (s.dmCity != city) { ++changes; same += s.dmCitySeed == seed ? 1 : 0; }
            else others += s.dmCitySeed != seed ? 1 : 0;
        }
    }
    // Garage: every line changes the shown vehicle only, except the copy
    bool garageOk = true;
    for (int row = 0; row < 11; ++row) {
        Settings s;
        s.dmVehicleArchetype = DmArchetype::ArmoredMuscle;
        const Settings was = s;
        HudAndMenus g;
        bool click = false;
        ControlInput down{}, right{};
        down.menuDown = right.menuRight = true;
        for (int i = 0; i < row; ++i) g.UpdateGarage(down, s, click);
        g.UpdateGarage(right, s, click);
        const bool changed = !(s.garage[1] == was.garage[1]);
        garageOk = garageOk && s.garage[0] == was.garage[0] && s.garage[2] == was.garage[2] && changed == (row >= 1 && row <= 8) && (s.dmVehicleArchetype != DmArchetype::ArmoredMuscle) == (row == 0);
        if (row != 9) continue;
        s.garage[1].horn = 5;
        ControlInput yes{}; yes.menuConfirm = true;
        g.UpdateGarage(yes, s, click);
        garageOk = garageOk && s.garage[0] == s.garage[1] && s.garage[2] == s.garage[1];
    }
    TraceLog(garageOk ? LOG_INFO : LOG_ERROR, "[GARAGE-TEST] 11 lignes [%s]", garageOk ? "OK" : "FAIL");
    const bool ok = changes >= 12 && same == 0 && others == 0 && garageOk;
    TraceLog(ok ? LOG_INFO : LOG_ERROR, "[CITY-MENU-TEST] %d changements de ville, %d avec le meme plan, %d plans changes par une autre ligne [%s]", changes, same, others, ok ? "OK" : "FAIL");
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
    int              level = 4; // Graphics level: Performance, Low, Medium, High, Ultra
};

const RenderStage kRenderStages[] = {
    { "menu",           AppState::Menu,           game::CameraMode::Chase,      DmCity::Neon,     DmAmbiance::CyberNight, VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
    { "preparation",    AppState::DeathmatchMenu, game::CameraMode::Chase,      DmCity::Miami,    DmAmbiance::Sunny,      VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
    { "garage",         AppState::Garage,         game::CameraMode::Chase,      DmCity::Miami,    DmAmbiance::Sunny,      VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
    { "combat pluie",   AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Realistic, false, false, true,  true,  AntiAliasing::FXAA },
    { "cockpit cel",    AppState::Racing,         game::CameraMode::Cockpit,    DmCity::Neon,     DmAmbiance::CyberNight, VisualQuality::Realistic, true,  false, true,  false, AntiAliasing::MSAA },
    { "contours",       AppState::Racing,         game::CameraMode::ChaseClose, DmCity::Miami,    DmAmbiance::Sunny,      VisualQuality::Realistic, false, true,  true,  false, AntiAliasing::Off },
    { "standard",       AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Standard,  false, false, false, false, AntiAliasing::Off },
    { "standard msaa",  AppState::Racing,         game::CameraMode::ChaseClose, DmCity::Neon,     DmAmbiance::CyberNight, VisualQuality::Standard,  false, true,  false, true,  AntiAliasing::MSAA },
    { "performance",    AppState::Racing,         game::CameraMode::Chase,      DmCity::Miami,    DmAmbiance::Sunny,      VisualQuality::Standard,  false, false, true,  false, AntiAliasing::FXAA, 0 },
    { "niveau bas",     AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Standard,  false, false, false, false, AntiAliasing::Off,  1 },
    { "niveau moyen",   AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA, 2 },
    { "niveau eleve",   AppState::Racing,         game::CameraMode::Chase,      DmCity::HongKong, DmAmbiance::NeonRain,   VisualQuality::Realistic, false, false, true,  true,  AntiAliasing::FXAA, 3 },
    { "pause",          AppState::Paused,         game::CameraMode::Chase,      DmCity::Neon,     DmAmbiance::Dusk,       VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
    { "resultats",      AppState::Results,        game::CameraMode::Chase,      DmCity::Neon,     DmAmbiance::NeonRain,   VisualQuality::Realistic, false, false, true,  false, AntiAliasing::FXAA },
};
// The host's rules on top of the settings of this PC
Settings WithRaceConfig(Settings s, const NetRaceConfig& cfg) {
    s.dmFormat = cfg.dmFormat;     s.dmTimeLimitSec = cfg.dmTimeLimitSec; s.dmKillLimit = cfg.dmKillLimit;
    s.dmBotCount = cfg.dmBotCount; s.dmCitySeed = cfg.dmCitySeed;         s.dmCity = cfg.dmCity;
    s.dmAmbiance = cfg.dmAmbiance; s.dmFunctionalDamage = cfg.dmFunctionalDamage; s.difficulty = cfg.difficulty;
    return s;
}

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
    const bool second    = opt.prepare != 0;             // Invisible until it takes the place of the first one
    const bool forPlayer = !opt.IsDevRun();
    bool       devRun    = opt.IsDevRun() || second;     // The second one works like a test until then
    if (second && !understudy::Attach(opt.prepare)) return 17;
    // Before the window opens: Windows closes a window that stays silent during these long checks
    const bool rulesOk   = !smokeTest || RunDeathmatchTests(true);

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | (forPlayer ? FLAG_VSYNC_HINT : 0) | (second ? FLAG_WINDOW_HIDDEN : 0));
    InitWindow(opt.width, opt.height, kGameTitle);
    if (!devRun || std::getenv("APEX_BG")) bg::MakeContexts();
    SetExitKey(KEY_NULL); // Escape opens the pause menu
    SetTargetFPS(devRun ? 0 : 120); // The smoke test shows the real headroom

    Persistence   persistence;
    Settings      settings;
    PlayerProfile profile;
    persistence.Init();
    if (forPlayer) persistence.LoadSettings(settings);
    persistence.LoadProfile(profile);
    DropLockedPerks(settings, profile);
    if (forPlayer && !second && settings.dmCitySeed == 2083u) settings.dmCitySeed = NextCitySeed(2083u, static_cast<uint32_t>(GetRandomValue(0, 0x7FFFFFFF))); // Never played yet, or always the same city before 3.10
    if (opt.seed >= 0)     settings.dmCitySeed         = static_cast<uint32_t>(opt.seed);
    if (opt.city >= 0) {
        settings.dmCity     = static_cast<DmCity>(opt.city % kDmCityCount);
        settings.dmAmbiance = DmCityAmbiance(settings.dmCity);
    }
    if (opt.ambiance >= 0) settings.dmAmbiance         = static_cast<DmAmbiance>(opt.ambiance % kDmAmbianceCount);
    if (opt.car >= 0)      settings.dmVehicleArchetype = static_cast<DmArchetype>(opt.car % kDmArchetypeCount);
    if (opt.look >= 0)      settings.Car().look        = opt.look & 0xFFFF;
    if (opt.body >= 0)      settings.Car().body        = opt.body % kLookBodyCount;
    if (opt.paint >= 0)     settings.Car().paint       = opt.paint % kPaintCount;
    if (opt.horn >= 0)      settings.Car().horn        = opt.horn % kHornCount;
    if (opt.killFx >= 0)    settings.Car().killFx      = opt.killFx % kKillFxCount;
    if (opt.accessory >= 0) settings.Car().accessory   = opt.accessory % kAccessoryCount;
    if (opt.country >= 0)   settings.Car().country     = opt.country % kCountryCount;
    if (opt.level >= 0)    ApplyGraphicsLevel(settings, opt.level);
    if (opt.mirror)        settings.chaseRearviewMirror = true;
    if (opt.cel)           settings.celShading = true;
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
    const double launchTime = GetTime();
    if (!devRun && !opt.noUpdate && settings.autoUpdate) updater.Start(opt.updateTest);
    if (!devRun) {
        if (settings.fullscreen) applyFullscreen(true);
        applyDisplaySync(settings.vsync, settings.fpsLimit);
    }

    // The menu is there at once. Shaders, textures and models are prepared behind it, then the city (see bg:: in loading.h).
    // Tests and screenshots do the same work on the spot, unless APEX_BG is set
    HudAndMenus ui;
    ui.loadingTip = GetRandomValue(0, 14);

    // Photographed surfaces missing (first launch, or update from a version without them). A newer game comes first
    TexturePack textures;
    const bool  mayFetch = forPlayer && settings.autoUpdate && !opt.benchmark;
    if (mayFetch && !second && settings.visualQuality == VisualQuality::Realistic && !TexturePack::Installed()) {
        auto screen = [&](const std::string& detail, float progress) {
            BeginDrawing();
            ClearBackground(Color{ 8, 10, 20, 255 });
            ui.DrawUpdateScreen("TEXTURES HD", detail, progress);
            EndDrawing();
        };
        while (updater.GetState() == UpdateState::Checking && GetTime() - launchTime < 4.0 && !WindowShouldClose()) screen("Recherche...", -1.0f);
        if (updater.GetState() != UpdateState::Available) {
            textures.Start(opt.updateTest);
            while (textures.GetState() == TexturePack::State::Working && !IsKeyPressed(KEY_ESCAPE) && !WindowShouldClose())
                screen("Telechargement : " + std::to_string(static_cast<int>(textures.GetProgress() * 100.0f)) + " %   (Echap : jouer tout de suite)", textures.GetProgress());
        }
    }
    bool hadPhotos = settings.visualQuality == VisualQuality::Realistic; // Already dealt with
    if (second && !TexturePack::Installed()) hadPhotos = false; // The download starts again once the first game has gone
    bool texturesTold = textures.GetState() == TexturePack::State::Done || textures.GetState() == TexturePack::State::Idle;
    const bool    behind = forPlayer || std::getenv("APEX_BG") != nullptr;
    VehicleAssets vehicles;
    Renderer      renderer;
    ScreenBlood   blood;
    HitchLog      hitch;
    if (settings.visualQuality == VisualQuality::Realistic) Realism::PrepareMaterials(); // Not needed, not read: saves memory on a modest PC
    Realism::loadBehind = forPlayer;
    std::atomic<bool> bootDone{ false };
    bool              booted = false, leaving = false;
    std::thread       bootThread, spareThread;
    std::atomic<bool> spareDone{ false };
    const std::string card = gfx::CardName();
    int               preparedMs = 0;
    double            bootFrom = GetTime();
    const bool        prepared = devRun || IsPrepared(persistence.GetSavesDir(), card, preparedMs);
    Understudy        other;                    // Prepares everything out of sight at the first launch of a version
    bool              waiting = !prepared && opt.plain && !std::getenv("APEX_ALONE") && other.Start();
    bool              handing = false, handed = false, allPrepared = false;
    double            waitFrom = GetTime(), handFrom = 0.0, quietFrom = GetTime();
    auto joinSpare = [&]() { bg::leaving = true; while (spareThread.joinable()) { bg::Pump(0.01); if (spareDone) spareThread.join(); } };
    auto boot = [&vehicles, &renderer, &blood, bootSettings = settings]() {
        vehicles.Build();
        renderer.Init(vehicles, bootSettings.visualQuality == VisualQuality::Realistic);
        blood.Init();
        renderer.PrepareShaders(bootSettings);
        renderer.FinishShaders();
        LoadTick("Preparation de la lumiere", 1.0f);
    };
    auto finishBoot = [&]() { // Once bootDone is set
        if (booted) return;
        if (bootThread.joinable()) bootThread.join();
        booted = true;
        if (behind && !devRun && !leaving) { // The shaders of the other quality, so that changing it in the options is immediate
            const int mine = renderer.ShaderFamily(settings);
            for (int f = 0; f < gfx::kFamilies; ++f) if (f != mine) gfx::ReserveOther(f);
            spareThread = std::thread([mine, &spareDone]() { bg::Enter(); bg::TakeContext(1); for (int f = 0; f < gfx::kFamilies; ++f) if (f != mine) gfx::PrepareOther(f); gfx::DropScratch(); bg::LeaveContext(); spareDone = true; });
            const int bootMs = static_cast<int>((GetTime() - bootFrom) * 1000.0);
            if (prepared && preparedMs == 0) NotePrepared(persistence.GetSavesDir(), card, std::max(1, bootMs));
            else if (prepared && bootMs > 1500 + 3 * preparedMs) { ForgetPrepared(persistence.GetSavesDir()); hitch.Note("Effets oublies par le pilote : prepares a part au prochain lancement"); }
        }
        hitch.Note(TextFormat("Effets et textures prets : %.0f ms", (GetTime() - launchTime) * 1000.0));
        TraceLog(LOG_INFO, "[LOAD] demarrage : %.0f ms, plus longue pause %.1f ms", (GetTime() - launchTime) * 1000.0, bg::LongestJob(true) * 1000.0);
    };
    auto startBoot = [&]() {
        waiting = handing = false;
        bootFrom = GetTime();
        bootThread = std::thread([boot, &bootDone]() { bg::Enter(); bg::TakeContext(0); boot(); gfx::DropScratch(); bg::LeaveContext(); bootDone = true; });
    };
    // The game closes: whatever was being prepared ends properly
    auto endBoot = [&]() {
        leaving = true;
        if (waiting) { booted = true; if (handed) other.Release(); else other.Stop(); }
        while (!booted) { bg::Pump(0.05); if (bootDone) finishBoot(); }
        joinSpare();
    };
    if (waiting)     bg::progress.step = "Premier lancement, preparation des effets";
    else if (behind) startBoot();
    else             { boot(); bootDone = true; finishBoot(); }
    if (devRun) while (!booted) { bg::Pump(0.05); if (bootDone) finishBoot(); }

    const double soundTime = GetTime();
    AudioSystem audio;
    if (!second) audio.Init();
    TraceLog(LOG_INFO, "[LOAD] sons : %.0f ms", (GetTime() - soundTime) * 1000.0);
    InputManager input;
    NetSession   net;
    if (!second) net.Init(persistence.GetSavesDir());
    ui.SyncInputsFromSettings(settings);

    // Newer release: installed before the first menu, then the new game takes over. Without an answer in time, the game starts
    bool updateNotice = false;
    {
        auto screen = [&](const std::string& title, const std::string& detail, float progress) {
            bg::Pump(0.004);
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
            if (waiting) other.Stop(); // It runs from the file to be replaced
            if (updater.InstallAndRelaunch(argc, argv)) {
                endBoot();
                audio.Shutdown();
                blood.Shutdown();
                renderer.Shutdown();
                vehicles.Unload();
                CloseWindow();
                return 0;
            }
            if (waiting) { if (other.Start()) waitFrom = GetTime(); else startBoot(); }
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
            for (int look = 0, n = 0; look < 65536; look += 1637, ++n) { // 41 styles per archetype, every silhouette in turn
                const VehicleModelSet& v = vehicles.GetCar(static_cast<DmArchetype>(k), look | ((n % kLookBodyCount) << kLookBodyShift));
                const Model* parts[] = { &v.primaryBody, &v.cabinPrimaryBody, &v.detailBody, &v.glassBody, &v.frontWheel, &v.rearWheel, &v.frontPart.detail };
                for (const Model* m : parts) modelsOk = modelsOk && m->meshCount > 0 && m->meshes[0].vertexCount > 0;
            }
        }
        // A silhouette never changes the length nor the width of the car: the hits are the same for all
        for (int k = 0; k < kDmArchetypeCount; ++k) for (int look : { 2077, 40961 }) {
            const BoundingBox ref = GetModelBoundingBox(vehicles.GetCar(static_cast<DmArchetype>(k), look).primaryBody);
            for (int b = 1; b < kLookBodyCount; ++b) {
                const BoundingBox box = GetModelBoundingBox(vehicles.GetCar(static_cast<DmArchetype>(k), look | (b << kLookBodyShift)).primaryBody);
                const bool same = std::fabs(box.min.x - ref.min.x) < 0.03f && std::fabs(box.max.x - ref.max.x) < 0.03f && std::fabs(box.min.z - ref.min.z) < 0.03f && std::fabs(box.max.z - ref.max.z) < 0.03f;
                if (!same) TraceLog(LOG_ERROR, "[MODEL-TEST] vehicule %d, carrosserie %d : taille differente", k, b);
                modelsOk = modelsOk && same;
            }
        }
        const WeaponModelSet& w = vehicles.Weapons();
        for (int a = 1; a < kAccessoryCount; ++a) modelsOk = modelsOk && w.accessory[a].meshCount > 0;
        for (const Model* m : { &w.toast, &w.popcorn, &w.turretBase, &w.turretBarrel, &w.rocket, &w.missile, &w.microRocket, &w.mine, &w.rocketPod[0], &w.rocketPod[1], &w.rocketPod[2],
                                &w.missileRail[0], &w.missileRail[1], &w.missileRail[2], &w.orbitalPod[0], &w.orbitalPod[1], &w.orbitalPod[2],
                                &w.ramBlade, &w.mineRack, &w.mineHatch, &w.flareBox, &w.hotPotato, &w.vortexCore, &w.ghostCore, &w.strikeDish, &w.switchCore, &w.empCoil, &w.nitroRig, &w.weaponCrate, &w.repairKit }) modelsOk = modelsOk && m->meshCount > 0;
        TraceLog(modelsOk ? LOG_INFO : LOG_ERROR, "[MODEL-TEST] %d vehicules x 41 styles, 28 pieces d'armement et 13 accessoires [%s]", kDmArchetypeCount, modelsOk ? "OK" : "FAIL");
        if (!modelsOk)                                   exitCode = 12;
        if (!shadersOk)                                  exitCode = 8;
        if (!TestPersistence(persistence.GetSavesDir())) exitCode = 10;
        if (!TestMusic())                                exitCode = 28;
        if (!TestCityMenu())                             exitCode = 29;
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
    float carSendAccum  = 0.0f;
    float scoreSendAccum = 0.0f;
    bool  humanSlot[8]  = {};
    bool  latchedFire2  = false; // Presses kept until the next physics step: never lost, never doubled
    bool  latchedFlares = false;
    bool  latchedHorn   = false;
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

    // City being built behind the menus. It takes the place of the current one when it is ready
    struct CityJob {
        CityArena         next;
        DeathmatchWorld   match;          // The AI match of the menus, set up in that city
        bool              emptying = false; // The previous city leaves the graphics card little by little
        std::thread       thread;
        std::atomic<bool> finished{ false };
        bool              running = false, ready = false; // ready: built, waiting for its turn
        uint32_t          seed = 0;
        DmCity            city = DmCity::Neon;
        int               detail = 0;
        double            t0 = 0.0;
        bool Is(const Settings& s) const { return seed == s.dmCitySeed && city == s.dmCity && detail == s.cityDetail; }
    } job;
    int cityDetailBuilt = -1;
    auto cityIs = [&](const Settings& s) {
        return booted && city.IsGpuReady() && city.GetSeed() == s.dmCitySeed && city.GetCity() == s.dmCity && cityDetailBuilt == s.cityDetail;
    };
    auto buildCity = [&](CityArena& into, uint32_t seed, DmCity which) {
        LoadTick("Plan de la ville", 0.0f);
        into.BuildCPUOnly(seed, which);
        if (!bg::Cancelled()) renderer.BuildCityModels(into);
    };
    auto startCityJob = [&](const Settings& s) {
        job.seed = s.dmCitySeed; job.city = s.dmCity; job.detail = s.cityDetail;
        job.finished = false; job.running = true; job.t0 = GetTime();
        bg::Cancel(false);
        bg::LongestJob(true);
        bg::progress.step = "Plan de la ville"; bg::progress.done = 0.0f;
        SetFacadeDetail(s.cityDetail);
        job.thread = std::thread([&job, &buildCity, rules = s, seed = job.seed, which = job.city, salt = static_cast<uint32_t>(GetRandomValue(1, 0x7FFFFFF))]() mutable {
            bg::Enter();
            bg::TakeContext(0);
            buildCity(job.next, seed, which);
            gfx::DropScratch();
            bg::LeaveContext();
            rules.dmMatchSeed = salt;
            if (job.next.IsGpuReady() && !bg::Cancelled()) job.match.SetupMatch(job.next, rules, true);
            job.finished = true;
        });
    };
    auto dropCityJob = [&]() { // Only once it is finished
        job.emptying = true;
        job.ready = false;
    };
    auto pollCityJob = [&]() {
        if (!job.running || !job.finished) return;
        job.thread.join();
        job.running = false;
        job.ready   = job.next.IsGpuReady() && !bg::Cancelled();
        if (!job.ready) dropCityJob();
        else {
            hitch.Note(TextFormat("Ville %s prete : %.0f ms", DmCityLabel(job.city), (GetTime() - job.t0) * 1000.0));
            blackbox::Event(TextFormat("Ville %s prete : %.0f ms", DmCityLabel(job.city), (GetTime() - job.t0) * 1000.0));
        }
        if (job.ready) TraceLog(LOG_INFO, "[LOAD] ville %s : %.0f ms, plus longue pause %.1f ms", DmCityLabel(job.city), (GetTime() - job.t0) * 1000.0, bg::LongestJob(true) * 1000.0);
    };
    auto takeCity = [&]() { // The match must start again right after
        const double t0 = GetTime();
        std::swap(city, job.next);
        std::swap(dm, job.match);
        dm.MovedTo(city);
        cityDetailBuilt = job.detail;
        dropCityJob();
        TraceLog(LOG_INFO, "[LOAD] ancienne ville rendue en %.1f ms", (GetTime() - t0) * 1000.0);
    };
    // Tests and screenshots: at once, whatever the time it takes
    auto ensureCityBuilt = [&](const Settings& s) {
        if (!devRun || cityIs(s)) return;
        if (behind) {
            startCityJob(s);
            while (!job.ready) { bg::Pump(0.05); pollCityJob(); }
            takeCity();
            while (!job.next.UnloadSome(1000)) {}
            job.emptying = false;
            return;
        }
        SetFacadeDetail(s.cityDetail);
        buildCity(city, s.dmCitySeed, s.dmCity);
        cityDetailBuilt = s.cityDetail;
    };

    auto resetSession = [&]() {
        resultsSaved = false;
        endTimer = carSendAccum = scoreSendAccum = accumulator = 0.0f;
        latchedFire1 = latchedFire2 = latchedFlares = latchedNitro = latchedReset = false;
        renderer.ResetCamera();
    };

    // Sculpts every car before the first picture: no hitch once the match is running
    auto buildCars = [&]() {
        const double t0 = GetTime();
        for (const auto& c : dm.GetCars()) vehicles.GetCar(c.archetype, c.look);
        TraceLog(LOG_INFO, "[LOAD] %d voitures en %.0f ms", static_cast<int>(dm.GetCars().size()), (GetTime() - t0) * 1000.0);
    };

    // What moves behind the menus. Its changes are hidden by a short black veil, the menu itself never stops
    enum class Behind { None, Shown, Leaving, Setting, Dressing }; // None: only the drawn skyline. Setting: a new match is being prepared aside. Dressing: one car built per picture
    Behind behindMenus = Behind::None;
    float  menuVeil    = 0.0f;
    size_t dressed     = 0;

    int matchNo = 0; // For the journal
    auto startMatch = [&](bool background) { // The city must be there
        dmSettings = settings;
        dmSettings.dmMatchSeed = devRun ? 0u : static_cast<uint32_t>(GetRandomValue(1, 0x7FFFFFF)); // New rivals every match
        spectate   = background;
        ensureCityBuilt(dmSettings);
        dmSettings.dmCity = city.GetCity(); dmSettings.dmCitySeed = city.GetSeed();
        dm.SetupMatch(city, dmSettings, background);
        if (!background) blackbox::Event(TextFormat("Partie n. %d, solo, %s, plan %u", ++matchNo, DmCityLabel(dmSettings.dmCity), dmSettings.dmCitySeed));
        if (!background && !devRun) dm.BeginCountdown();
        if (background && !devRun) { behindMenus = Behind::Dressing; menuVeil = 1.0f; dressed = 0; }
        else                       { behindMenus = Behind::Shown;    menuVeil = 0.0f; buildCars(); }
        resetSession();
    };

    // The same for the menus, without holding them: under the veil, nobody else reads the city meanwhile
    std::future<void> setting;
    DeathmatchWorld   staged;
    auto dressMenus = [&]() {
        spectate = true;
        dmSettings = settings;
        dmSettings.dmCity = city.GetCity(); dmSettings.dmCitySeed = city.GetSeed();
        dm.SetAmbiance(settings.dmAmbiance);
        behindMenus = Behind::Dressing; menuVeil = 1.0f; dressed = 0;
        resetSession();
    };
    auto startBehind = [&]() {
        spectate = true;
        behindMenus = Behind::Setting; menuVeil = 1.0f;
        Settings rules = settings;
        rules.dmCity = city.GetCity(); rules.dmCitySeed = city.GetSeed();
        rules.dmMatchSeed = static_cast<uint32_t>(GetRandomValue(1, 0x7FFFFFF));
        setting = std::async(std::launch::async, [&staged, &city, rules]() { bg::Enter(); staged.SetupMatch(city, rules, true); });
    };

    auto goTo = [&](AppState next) {
        appState = next;
        ui.ResetSelection();
    };

    // Back to a menu: the AI match restarts behind it, unless it is already running
    auto goToMenu = [&](AppState next) {
        if (!spectate && city.IsGpuReady()) startBehind();
        goTo(next);
    };

    auto startMatchMp = [&](const NetRaceConfig& cfg, int localSlot) {
        dmSettings = WithRaceConfig(settings, cfg);
        spectate = false;
        dm.SetupMultiplayerMatch(city, dmSettings, localSlot, net.GetPlayers(), net.IsHost());
        dm.BeginCountdown();
        blackbox::Event(TextFormat("Partie n. %d, en ligne (%s, %d joueurs), %s, plan %u", ++matchNo, net.IsHost() ? "hote" : "invite", static_cast<int>(net.GetPlayers().size()), DmCityLabel(dmSettings.dmCity), dmSettings.dmCitySeed));
        const auto& lobby = net.GetPlayers();
        for (int i = 0; i < 8; ++i) humanSlot[i] = (i < static_cast<int>(lobby.size()) && lobby[i].connected);
        behindMenus = Behind::Shown; menuVeil = 0.0f;
        buildCars();
        resetSession();
        goTo(AppState::Racing);
    };

    // A match was asked for: it starts at once if its city is there, otherwise behind the loading screen
    enum class Asked { Nothing, Solo, Online };
    Asked         asked = Asked::Nothing;
    NetRaceConfig askedCfg{};
    int           askedSlot = 0;
    float         loadShown = 0.0f;
    auto askedSettings = [&]() { return asked == Asked::Online ? WithRaceConfig(settings, askedCfg) : settings; };
    auto serveAsked = [&]() {
        if (asked == Asked::Nothing || behindMenus == Behind::Setting || !cityIs(askedSettings())) return;
        const Asked what = asked;
        asked = Asked::Nothing;
        if (what == Asked::Online) startMatchMp(askedCfg, askedSlot);
        else { startMatch(false); goTo(AppState::Racing); }
    };
    auto askSolo   = [&]() { asked = Asked::Solo; loadShown = 0.0f; ui.loadingTip = GetRandomValue(0, 14); serveAsked(); };
    auto askOnline = [&](const NetRaceConfig& cfg, int slot) { asked = Asked::Online; askedCfg = cfg; askedSlot = slot; loadShown = 0.0f; ui.loadingTip = GetRandomValue(0, 14); serveAsked(); };

    // A match of this player is over or given up: the next one is played in another city. Online, everybody gets the city of the host
    auto rollCity = [&]() {
        if (devRun || spectate || resultsSaved || (dm.IsMultiplayer() && !net.IsHost())) return;
        settings.dmCitySeed = NextCitySeed(dmSettings.dmCitySeed, static_cast<uint32_t>(GetRandomValue(0, 0x7FFFFFFF)));
        saveSettings();
    };

    // Decides which city to build, once per picture
    float     settle = 0.0f;       // The player may still be scrolling through the cities
    Settings  settling = settings;
    float     loadBar = 0.0f;      // Seconds left for the small bar of the menus
    auto followCity = [&](float dt) {
        bg::Pump(asked != Asked::Nothing ? 0.012 : 0.003);
        if (!booted) { if (!bootDone) return; finishBoot(); }
        pollCityJob();
        if (job.emptying && !job.running && behindMenus != Behind::Setting) job.emptying = !job.next.UnloadSome(25);
        const bool menus = spectate || !city.IsGpuReady();
        const bool ahead = !menus && appState == AppState::Results && !(dm.IsMultiplayer() && !net.IsHost()); // Built while the results are being read, taken later
        if (asked == Asked::Nothing && !menus && !ahead) { if (job.running) bg::Cancel(true); if (job.ready) dropCityJob(); return; }
        Settings want = askedSettings();
        if (asked == Asked::Nothing && appState == AppState::Lobby && !net.IsHost() && net.IsOnlineActive()) want = WithRaceConfig(settings, net.GetRaceConfig()); // The host's city, ahead of the start
        if (want.dmCity != settling.dmCity || want.dmCitySeed != settling.dmCitySeed || want.cityDetail != settling.cityDetail) settle = 0.35f;
        settling = want;
        settle   = std::max(0.0f, settle - dt);
        if (job.running && !job.Is(want)) bg::Cancel(true);
        if (job.ready && !job.Is(want)) dropCityJob();
        if (cityIs(want)) { if (job.running) bg::Cancel(true); return; }
        if (!job.running && !job.ready && !job.emptying && behindMenus != Behind::Setting && (settle <= 0.0f || asked != Asked::Nothing || !city.IsGpuReady())) startCityJob(want);
        if (!job.ready || behindMenus == Behind::Setting) return;
        if (asked != Asked::Nothing) takeCity();
        else if (ahead) return;
        else if (behindMenus == Behind::Shown) behindMenus = Behind::Leaving; // Taken when the veil is down
        else if (behindMenus == Behind::None)  { menuVeil = std::min(1.0f, menuVeil + dt / 0.18f); if (menuVeil >= 1.0f) { takeCity(); dressMenus(); } }
        else if (behindMenus == Behind::Dressing) { takeCity(); dressMenus(); }
    };
    auto updateBehindMenus = [&](float dt) {
        if (behindMenus == Behind::Leaving) {
            menuVeil = std::min(1.0f, menuVeil + dt / 0.18f);
            if (menuVeil >= 1.0f) { if (job.ready) { takeCity(); dressMenus(); } else startBehind(); }
        } else if (behindMenus == Behind::Setting) {
            if (setting.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            setting.get();
            std::swap(dm, staged);
            dressMenus();
        } else if (behindMenus == Behind::Dressing) {
            const auto& cars = dm.GetCars();
            if (dressed < cars.size()) { vehicles.GetCar(cars[dressed].archetype, cars[dressed].look); ++dressed; }
            else behindMenus = Behind::Shown;
        } else if (behindMenus == Behind::Shown) menuVeil = std::max(0.0f, menuVeil - dt / 0.40f);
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
        latchedHorn   = latchedHorn   || ctrl.horn;
        accumulator += frameDt;
        while (accumulator >= kPhysics.fixedDt) {
            ControlInput stepCtrl  = ctrl;
            stepCtrl.firePrimary   = ctrl.firePrimary || latchedFire1;
            stepCtrl.nitro         = ctrl.nitro || latchedNitro;
            stepCtrl.fireSecondary = latchedFire2;
            stepCtrl.useFlares     = latchedFlares;
            stepCtrl.horn          = latchedHorn;
            latchedHorn = false;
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

    // Voice: who is near, on which side, and the kills between two players
    std::vector<std::pair<int, int>> kills;
    auto updateVoice = [&](float dt, const ControlInput& ctrl, bool fighting) {
        VoiceFrame f;
        f.pushToTalk = ctrl.talk;
        f.focused    = IsWindowFocused() && !IsWindowMinimized();
        f.inMatch    = fighting;
        dm.ConsumeKills(kills);
        if (fighting) {
            const Camera3D& cam = renderer.GetCamera();
            const Vector3 right = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(cam.target, cam.position), cam.up));
            const auto& cars = dm.GetCars();
            for (int i = 0; i < kVoiceSlots && i < static_cast<int>(cars.size()); ++i) {
                const Vector3 d = Vector3Subtract(cars[static_cast<size_t>(i)].pos, cam.position);
                f.distance[i] = Vector3Length(d);
                f.side[i]     = Vector3DotProduct(d, right) / std::max(1.0f, f.distance[i]);
            }
        }
        net.UpdateVoice(settings, f, dt);
        if (!fighting) return;
        const auto& lobby = net.GetPlayers();
        auto human = [&](int slot) { return slot >= 0 && slot < static_cast<int>(lobby.size()) && slot < kVoiceSlots && lobby[static_cast<size_t>(slot)].connected; };
        for (const auto& k : kills) if (human(k.first) && human(k.second)) net.Voice().OnKill(k.first, k.second);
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
    bool  oldSettings = !devRun && persistence.SettingsAreOld(); // The levels cost more than before 3.9.0: checked once, only ever lowered
    bool  benchAsked   = opt.benchmark;
    bool  measureAsked = !devRun && (!persistence.HasSettings() || oldSettings); // First launch

    AppState garageFrom = AppState::Menu; // Where the Garage goes back to
    int  revealIn = 0;            // Pictures left before the second game shows itself
    bool takeFocus = true;
    bool arrived  = false;        // Until the first one has gone
    if (second) {
        // Draws once everything the driver only finishes when it is used, exactly as the game does
        Passage p;
        bool called = false;
        auto draw = [&](const Settings& s, game::CameraMode cam, bool background, int pictures) {
            for (int f = 0; f < pictures && !(called = called || understudy::Called(p)); ++f) {
                stepMatch(1.0f / 60.0f, ControlInput{});
                dm.BeginSmoothView(accumulator / kPhysics.fixedDt);
                renderer.UpdateDeathmatchCamera(1.0f / 60.0f, dm, city, vehicles, cam, background, false);
                BeginDrawing();
                ClearBackground(BLACK);
                renderer.DrawDeathmatchWorld(dm, city, vehicles, s, cam, background);
                if (background) { renderer.DrawGarage(vehicles, s.dmVehicleArchetype, s.FullLook(), 0.0f); ui.DrawDeathmatchMenu(s, false, renderer.GetGarageTexture(), profile); }
                else            { blood.Draw(1.0f); ui.DrawDeathmatchHUD(dm, city, s, renderer.GetCamera(), false, renderer.GetMirrorTexture(), nullptr); }
                EndDrawing();
                dm.EndSmoothView();
            }
        };
        startMatch(true);
        draw(settings, camMode, true, 90);   // Some paths only open after a while: water forgotten, shadows kept
        for (int c = 0; c < kCameraModeCount; ++c) draw(settings, static_cast<game::CameraMode>(c), false, 6);
        understudy::SetReady(1);
        for (int f = 0; f < gfx::kFamilies; ++f) if (!(called = called || understudy::Called(p))) gfx::PrepareOther(f); // Materials that no picture above has shown
        for (int level = kGraphicsLevelCount - 1; level >= 0 && !called; --level) { // Levels and options the player may choose later on
            Settings s = settings;
            ApplyGraphicsLevel(s, level);
            for (AntiAliasing aa : { AntiAliasing::Off, AntiAliasing::FXAA, AntiAliasing::MSAA }) { s.antialiasing = aa; draw(s, camMode, true, 4); }
            s.celShading = !s.celShading;   draw(s, camMode, true, 4);
            s.inkOutlines = !s.inkOutlines; draw(s, camMode, true, 4);
        }
        allPrepared = !called;
        understudy::SetReady(2);
        while (!called) {
            called = understudy::Called(p);
            if (!called && understudy::FrontGone()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (!called) shouldQuit = true;
        else { // From here on, this is the game
            devRun = false;
            persistence.LoadSettings(settings);
            camMode = settings.cameraMode;
            lastTrackIdx = settings.musicTrackIndex;
            measureAsked = p.measure; benchAsked = p.bench; oldSettings = p.oldSettings;
            audio.Init();
            audio.SelectMusicTrack(p.track, true);
            net.Init(persistence.GetSavesDir());
            ui.SyncInputsFromSettings(settings);
            SetWindowSize(p.w, p.h);
            SetWindowPosition(p.x, p.y);
            if (settings.fullscreen) applyFullscreen(true);
            applyDisplaySync(settings.vsync, settings.fpsLimit);
            spectate = true; behindMenus = Behind::Shown; menuVeil = 1.0f;
            dm.SetAmbiance(settings.dmAmbiance);
            resetSession();
            goTo(static_cast<AppState>(p.screen));
            ui.SetRows(p.row);
            if (p.play) askSolo();
            if (!p.focused) bg::KeepFocusElsewhere();
            takeFocus = p.focused;
            revealIn = 3;
            arrived  = true;
        }
    } else if (smokeTest) {
        beginStage(0);
    } else if (shotMode) {
        if (opt.screen == "lobby") net.CreateLanLobby(settings, 27063);
        camMode = settings.cameraMode = static_cast<game::CameraMode>(std::clamp(opt.cam, 0, kCameraModeCount - 1));
        if (opt.screen == "loading") {
            BeginDrawing(); ui.DrawLoadingScreen(static_cast<int>(settings.dmCity), "Construction des immeubles", opt.shotAt); rlDrawRenderBatchActive();
            Image im = LoadImageFromScreen(); ExportImage(im, opt.shotFile.c_str()); UnloadImage(im); EndDrawing();
            CloseWindow();
            return 0;
        }
        startMatch(true);
        const std::string& sc = opt.screen;
        goTo(sc == "menu" || sc == "options" ? AppState::Menu : sc == "setup" ? AppState::DeathmatchMenu : sc == "garage" ? AppState::Garage
           : sc == "multi" ? AppState::MultiplayerMenu : sc == "browser" ? AppState::ServerBrowser : sc == "lobby" ? AppState::Lobby
           : sc == "pause" ? AppState::Paused : sc == "results" ? AppState::Results : AppState::Racing);

        if (sc == "options") ui.OpenOptions(opt.cam);
        ui.ShowVoiceForShot(opt.voice); // --voice 1 = question, 2 = page, 3 = in a match
        if (sc == "results") profile.lastUnlocks = 1u | (1u << 17); // To see the announcement
    } else if (opt.startMatch) {
        askSolo();
    }

    // Finds the highest graphics level this PC holds with some margin: a short run of each one, from the best down
    // Tries the levels one after the other on the world being shown, from the finest. The menus stay in use meanwhile
    struct { int level = 0, n = 0; double t0 = 0.0; Settings tried; bool On() const { return level > 0; } } trial;
    auto stopTrial = [&]() { trial.level = 0; if (!devRun) applyDisplaySync(settings.vsync, settings.fpsLimit); };
    bool firstTrial = true;
    auto startTrial = [&]() {
        measureAsked = false;
        ClearWindowState(FLAG_VSYNC_HINT);
        SetTargetFPS(0);
        trial.level = kGraphicsLevelCount - 1; trial.n = 0; trial.tried = settings;
        ApplyGraphicsLevel(trial.tried, trial.level);
    };
    auto stepTrial = [&]() { // After each picture
        ui.ShowNotice("ESSAI DES REGLAGES GRAPHIQUES...", 0.5f);
        if (!renderer.PhotosReady(trial.tried)) { trial.n = 0; return; }
        ++trial.n;
        if (trial.n <= 14) { trial.t0 = GetTime(); return; } // The first pictures prepare the shadows and the reflections
        const double spent = GetTime() - trial.t0;
        if (trial.n < 14 + 45 && spent < 0.8) return;
        const int    hz     = std::max(30, GetMonitorRefreshRate(GetCurrentMonitor()));
        const float  target = static_cast<float>(settings.fpsTarget > 0 ? settings.fpsTarget : std::min({ settings.fpsLimit > 0 ? settings.fpsLimit : hz, hz, 120 }));
        const float  budget = 0.70f / target, mean = static_cast<float>(spent / (trial.n - 14));
        TraceLog(LOG_INFO, "[GRAPHICS] %s : %.1f ms (limite %.1f ms)", kGraphicsPresets[trial.level].name, mean * 1000.0f, budget * 1000.0f);
        int best = trial.level;
        if (mean > budget) {
            if (--best > 0) { trial.level = best; trial.n = 0; trial.tried = settings; ApplyGraphicsLevel(trial.tried, best); return; }
        }
        const int had = static_cast<int>(GetGraphicsLevel(settings));
        const bool own = had >= kGraphicsLevelCount && settings.visualQuality == VisualQuality::Standard; // Hand-made light settings
        if (firstTrial && oldSettings && (own || best >= std::min(had, kGraphicsLevelCount - 1))) { // The choice of the player holds
            firstTrial = false;
            stopTrial();
            settingsChanged();
            return;
        }
        firstTrial = false;
        ApplyGraphicsLevel(settings, best);
        if (best <= static_cast<int>(GraphicsLevel::Medium) && settings.fpsTarget == 0) settings.fpsTarget = -1; // Modest PC: the definition gives way before the fluidity
        stopTrial();
        settingsChanged();
        ui.ShowNotice(std::string("REGLAGE GRAPHIQUE CONSEILLE : ") + kGraphicsPresets[best].name + "  (modifiable dans les options)", 6.0f);
    };
    // Measures every graphics level in the three cities, always with the same cars and the same course, and writes the result in a file
    if (benchAsked) measureAsked = false;
    auto runBenchmark = [&]() {
        benchAsked = false;
        static const char* kSecs = std::getenv("APEX_BENCH_SEC"); // Tests
        const float   seconds = kSecs ? static_cast<float>(std::atof(kSecs)) : 5.0f;
        const Settings kept = settings;
        const game::CameraMode keptCam = camMode;
        BenchmarkReport report;
        FrameMeter      meter;
        bool  stop = false;
        float done = 0.0f;
        const float total = static_cast<float>(kDmCityCount * (kGraphicsLevelCount + 2));
        std::string doing;
        auto stopped = [&]() { stop = stop || WindowShouldClose() || IsKeyPressed(KEY_ESCAPE) || IsGamepadButtonPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT); return stop; };
        auto quiet = [&]() { ClearWindowState(FLAG_VSYNC_HINT); SetTargetFPS(0); };
        auto waitScreen = [&](const std::string& detail, float part) {
            blackbox::Step("mesure des FPS, attente");
            BeginDrawing();
            ClearBackground(Color{ 8, 10, 20, 255 });
            ui.DrawUpdateScreen("MESURE DES FPS", detail + "   (Echap : arreter)", std::min(1.0f, (done + part) / total));
            EndDrawing();
        };
        quiet();
        while (gfx::OtherBusy() && !stopped()) { waitScreen("Preparation", 0.0f); bg::Pump(0.01); }
        renderer.SetAutoScale(100);
        renderer.SetGrey(0.0f);
        camMode = game::CameraMode::Chase;
        auto drawFrame = [&](const Settings& s, float dt, bool moving, bool timed) {
            if (moving) {
                stepMatch(dt, ControlInput{});
                dm.BeginSmoothView(accumulator / kPhysics.fixedDt);
                renderer.UpdateDeathmatchCamera(dt, dm, city, vehicles, camMode, false, false);
            }
            blackbox::Frame();
            blackbox::Step("mesure des FPS");
            BeginDrawing();
            if (timed) meter.BeginFrame();
            ClearBackground(BLACK);
            renderer.DrawDeathmatchWorld(dm, city, vehicles, s, camMode, false);
            ui.DrawDeathmatchHUD(dm, city, s, renderer.GetCamera(), false, renderer.GetMirrorTexture(), nullptr);
            ui.ShowNotice(doing, 1.0f);
            ui.DrawNotice();
            rlDrawRenderBatchActive();
            if (timed) meter.EndFrame();
            EndDrawing();
            if (timed) meter.Shown();
            if (moving) dm.EndSmoothView();
        };
        // The same match from its start, whatever the speed of this PC
        auto newMatch = [&](const Settings& s) {
            Settings m = s;
            m.dmMatchSeed = 2083;
            dmSettings = m;
            spectate = true;
            dm.SetupMatch(city, m, true);
            buildCars();
            resetSession();
        };
        auto run = [&](const Settings& s, const std::string& name) {
            newMatch(s);
            while (!renderer.PhotosReady(s) && !stopped()) { bg::Pump(0.01); drawFrame(s, 0.0f, false, false); } // Textures read on the first visit
            for (int f = 0; f < (kSecs ? 4 : 90) && !stopped(); ++f) drawFrame(s, 1.0f / 30.0f, true, false); // Three seconds of driving: the cars have left, the driver has everything
            for (const double w0 = GetTime(); !kSecs && GetTime() - w0 < 1.0 && !stopped();) drawFrame(s, 0.0f, false, false); // Everything the first pictures prepare is over
            if (stop) return;
            meter.Start();
            const double t0 = GetTime();
            double before = t0;
            while (GetTime() - t0 < seconds && !stopped()) {
                const double now = GetTime();
                drawFrame(s, std::clamp(static_cast<float>(now - before), 0.0005f, kPhysics.maxFrameDt), true, true);
                before = now;
            }
            meter.Stop();
            if (stop) return;
            const int scale = s.renderScale;
            report.rows.push_back({ DmCityLabel(s.dmCity), name, meter.Fps(), meter.LowFps(), meter.GpuMs(), meter.CpuMs(), GetScreenWidth() * scale / 100, GetScreenHeight() * scale / 100, meter.Frames() });
            const BenchmarkRow& r = report.rows.back();
            TraceLog(LOG_INFO, "[BENCH] %s %s : %.1f FPS, 1%% bas %.1f, carte %.2f ms, processeur %.2f ms", r.city.c_str(), r.name.c_str(), r.fps, r.low, r.gpu, r.cpu);
        };
        for (int c = 0; c < kDmCityCount && !stop; ++c) {
            for (int level = kGraphicsLevelCount - 1; level >= 0 && !stop; --level) {
                Settings s = kept;
                ApplyGraphicsLevel(s, level);
                s.dmCity = static_cast<DmCity>(c); s.dmCitySeed = 2083; s.dmAmbiance = DmCityAmbiance(s.dmCity);
                s.dmBotCount = 8; s.antialiasing = AntiAliasing::FXAA; s.postProcessing = true; s.steadyImage = true;
                s.celShading = s.inkOutlines = false; s.chaseRearviewMirror = false; s.showFps = false;
                const std::string what = std::string(DmCityLabel(s.dmCity)) + ", niveau " + kGraphicsPresets[level].name;
                doing = "MESURE DES FPS : " + what + "   (ECHAP : ARRETER)";
                if (!cityIs(s)) {
                    while (job.running) { bg::Cancel(true); waitScreen(what, 0.0f); bg::Pump(0.01); pollCityJob(); }
                    if (job.ready && !job.Is(s)) dropCityJob();
                    if (!job.ready) startCityJob(s);
                    while (!job.ready && !stopped()) { waitScreen(what, bg::progress.done); bg::Pump(0.03); pollCityJob(); if (!job.running && !job.ready) break; }
                    if (stop || !job.ready) { stop = true; break; }
                    takeCity();
                    while (!job.next.UnloadSome(1000)) {} // Two cities in the memory of the card would spoil the measure
                    job.emptying = false;
                }
                run(s, kGraphicsPresets[level].name);
                done += 1.0f;
                if (stop || level != kGraphicsLevelCount - 1) continue;
                gfx::savings = { false, false, false, false, false };
                run(s, "ULTRA sans les 5 optim.");
                done += 1.0f;
                gfx::savings = {};
                // Still picture: each saving alone. Several short turns, in case the card changes its speed
                static const std::pair<const char*, bool gfx::Savings::*> kSavings[] = {
                    { "1. Rue calculee une fois", &gfx::Savings::streetOnce }, { "2. Ombres fixes gardees", &gfx::Savings::keepShadows }, { "3. Moins de lectures d'ombre", &gfx::Savings::fewReads },
                    { "4. Mobilier lointain simplifie", &gfx::Savings::farProps }, { "5. Reflets si l'eau se voit", &gfx::Savings::seenWater } };
                if (!stop) newMatch(s);
                for (int f = 0; f < (kSecs ? 4 : 90) && !stopped(); ++f) drawFrame(s, 1.0f / 30.0f, true, false);
                for (const auto& [name, flag] : kSavings) {
                    float sum[2] = {};
                    for (int turn = 0; turn < (kSecs ? 2 : 4) && !stop; ++turn) {
                        gfx::savings.*flag = turn % 2 == 0;
                        for (int f = 0; f < 50 && !stopped(); ++f) { // The first ones settle; 50: the water is forgotten after 45
                            if (kSecs && f > 3) break;
                            drawFrame(s, 0.0f, false, false);
                        }
                        meter.Start();
                        const double t0 = GetTime();
                        for (int f = 0; (f < (kSecs ? 2 : 30) || GetTime() - t0 < 0.25) && GetTime() - t0 < 1.5 && !stopped(); ++f) drawFrame(s, 0.0f, false, true);
                        meter.Stop();
                        sum[turn % 2] += (kSecs ? 1.0f : 0.5f) * meter.GpuMs();
                    }
                    gfx::savings = {};
                    if (!stop) report.savings.push_back({ DmCityLabel(s.dmCity), name, sum[0], sum[1] });
                }
                done += 1.0f;
            }
        }
        gfx::savings = {};
        report.complete = !stop;
        const std::string path = report.rows.empty() ? "" : report.Save(persistence.GetSavesDir());
        meter.Shutdown();
        // Result on the screen until a key is pressed
        const double shownAt = GetTime();
        while (!report.rows.empty() && !WindowShouldClose() && !opt.benchmark) {
            if (GetTime() - shownAt > 0.5 && (GetKeyPressed() != 0 || IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsGamepadButtonPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_DOWN))) break;
            blackbox::Step("resultat de la mesure");
            BeginDrawing();
            ClearBackground(Color{ 8, 10, 20, 255 });
            ui.DrawBenchmark(report, path);
            EndDrawing();
        }
        settings = kept;
        camMode  = keptCam;
        if (!devRun) applyDisplaySync(settings.vsync, settings.fpsLimit);
        if (city.IsGpuReady()) startMatch(true); // The city of the menus comes back by itself afterwards
        goTo(AppState::Menu);
        if (opt.benchmark) shouldQuit = true;
    };
    AutoScale autoScale;
    bool demoDone = false;

    FramePacer pacer;
    const bool noWorld = std::getenv("APEX_NOWORLD") != nullptr; // Tests of the menus on a machine without a graphics card
    bool menuSeen = false;
    int liveFrames = 0, firstFrames = 0;
    float worstFirst = 0.0f;
    if (!devRun) {
        if (waiting) hitch.Open(persistence.GetSavesDir(), "/freezes_menu.txt"); else hitch.Open(persistence.GetSavesDir());
        hitch.Note(std::string("Images lentes de cette partie. Carte : ") + gfx::CardName() + (bg::SharesCard() ? "" : "  (sans second acces)"));
    }
    // What was going on, written while playing: the only trace left when the driver stops answering
    static const char* kBoxTest = std::getenv("APEX_BOX"); // Tests: "on", "hang" = eight seconds of silence, "crash"
    bool boxAsked = false;
    int  boxTest  = 0;
    auto tellBox  = [&](bool inMatch) {
        if (!blackbox::IsOpen()) return;
        static const char* kScreens[] = { "menu", "preparation du combat", "garage", "multijoueur", "liste des salons", "salon", "combat", "pause", "resultats" };
        blackbox::Facts f;
        const DmCar& me = dm.GetPlayer();
        f.screen = kScreens[static_cast<int>(appState)];
        f.city = city.GetCity(); f.seed = city.GetSeed();
        f.match = inMatch; f.online = dm.IsMultiplayer(); f.host = f.online && net.IsHost();
        f.match_no = matchNo; f.players = f.online ? static_cast<int>(net.GetPlayers().size()) : 1;
        f.clock = dm.GetMatchTime(); f.speed = std::fabs(me.forwardSpeed) * 3.6f; f.pos = me.pos; f.weapon = DmWeaponLabel(me.secondaryWeapon);
        f.cars = static_cast<int>(dm.GetCars().size());
        for (const DmCar& c : dm.GetCars()) { f.carsAlive += c.alive; f.potatoes += c.potatoTimer > 0.0f; f.ghosts += c.ghostTimer > 0.0f; }
        for (const DmProjectile& p : dm.GetProjectiles()) if (p.active) ++(p.shell >= 0 ? f.shells : p.kind == DmWeaponKind::HomingMissiles ? f.missiles : f.rockets);
        for (const DmStrikeZone& z : dm.GetStrike()) f.strikes += !z.done;
        for (const CityBuilding& b : city.GetBuildings()) f.falling += b.state == CityBuildingState::Collapsing;
        f.mines = static_cast<int>(dm.GetMines().size()); f.vortices = static_cast<int>(dm.GetVortices().size());
        f.tracers = static_cast<int>(dm.GetTracers().size()); f.shockwaves = static_cast<int>(dm.GetShockwaves().size());
        f.particles = static_cast<int>(dm.GetParticles().size()); f.debris = static_cast<int>(dm.GetDebris().size());
        f.bits = static_cast<int>(dm.GetBits().size()); f.wrecks = static_cast<int>(dm.GetWrecks().size());
        blackbox::Tell(f);
        blackbox::TellSettings(trial.On() ? trial.tried : settings, devRun || settings.fpsTarget == 0 || trial.On() ? 100 : autoScale.Percent());
    };
    while (!WindowShouldClose() && !shouldQuit) {
        hitch.Begin();
        if (!boxAsked && !waiting && (!devRun || kBoxTest)) { boxAsked = true; blackbox::Open(persistence.GetSavesDir(), gfx::CardName()); }
        blackbox::Frame();
        blackbox::Step("commandes");
        if (kBoxTest && ++boxTest == 200) {
            if (std::strcmp(kBoxTest, "hang") == 0)  std::this_thread::sleep_for(std::chrono::seconds(8));
            if (std::strcmp(kBoxTest, "crash") == 0) { volatile int* nowhere = nullptr; *nowhere = 1; }
        }
        if (!devRun && ++liveFrames == 180) Updater::Cleanup(); // This version runs: the previous one is no longer needed
        if (updateNotice && updater.GetState() != UpdateState::Checking) { // The answer came too late
            updateNotice = false;
            if (updater.GetState() == UpdateState::Available) ui.ShowNotice("VERSION " + updater.GetOnlineVersion() + " DISPONIBLE : RELANCEZ LE JEU", 8.0f);
        }
        // The player asked for the realistic picture later on: same download, behind the game
        const bool wantsPhotos = settings.visualQuality == VisualQuality::Realistic;
        if (mayFetch && !arrived && wantsPhotos && !hadPhotos && textures.GetState() == TexturePack::State::Idle && updater.GetState() != UpdateState::Available) {
            if (!TexturePack::Installed()) { textures.Start(opt.updateTest); texturesTold = textures.GetState() == TexturePack::State::Idle; if (!texturesTold) ui.ShowNotice("TEXTURES HD : TELECHARGEMENT EN COURS", 5.0f); }
        }
        if (!arrived) hadPhotos = wantsPhotos;
        if (!texturesTold && textures.GetState() == TexturePack::State::Done)   { texturesTold = true; ui.ShowNotice("TEXTURES HD PRETES : RELANCEZ LE JEU", 8.0f); }
        if (!texturesTold && textures.GetState() == TexturePack::State::Failed) { texturesTold = true; ui.ShowNotice("TEXTURES HD NON INSTALLEES : " + textures.GetError(), 6.0f); }
        float frameDt = std::min(pacer.Smooth(GetFrameTime()), kPhysics.maxFrameDt);
        if (frameDt <= 0.0f || shotMode) frameDt = 1.0f / 60.0f;

        const float speedNorm = std::clamp(std::fabs(dm.GetPlayer().forwardSpeed) / 80.0f, 0.0f, 1.0f);
        input.Update(frameDt, speedNorm, settings);
        const ControlInput ctrl = devRun || handing ? ControlInput{} : input.Get();

        // First launch of a version: the second game is getting ready
        if (waiting) {
            const int step = other.Ready();
            bg::progress.done = std::max(bg::progress.done.load(), step >= 2 ? 1.0f : step == 1 ? 0.55f : 0.5f * (1.0f - std::exp(-static_cast<float>(GetTime() - waitFrom) / 8.0f)));
            if (GetKeyPressed() != 0 || IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsKeyDown(KEY_ENTER) || IsKeyDown(KEY_UP) || IsKeyDown(KEY_DOWN) || IsKeyDown(KEY_LEFT) || IsKeyDown(KEY_RIGHT) || ctrl.menuBack) quietFrom = GetTime();
            const bool goodPlace = appState == AppState::Menu ? !ui.InOptions() : appState == AppState::DeathmatchMenu || appState == AppState::MultiplayerMenu;
            const bool quiet     = GetTime() - quietFrom > 0.4 && textures.GetState() != TexturePack::State::Working;
            if (handing) {
                if (other.Shown()) { handed = true; shouldQuit = true; }
                else if (GetTime() - handFrom > 20.0) { other.Stop(); startBoot(); }
            } else if (!other.Alive() || (step == 0 && GetTime() - waitFrom > 120.0)) { // Alone, as before
                other.Stop();
                startBoot();
            } else if (!IsWindowMinimized() && ((step >= 1 && asked == Asked::Solo) || (step >= 2 && goodPlace && quiet))) {
                std::snprintf(settings.lastLanIp, sizeof(settings.lastLanIp), "%s", ui.GetLanIpInput().c_str());
                saveSettings();
                persistence.Flush();
                Passage p;
                p.screen = static_cast<int>(appState);
                ui.GetRows(p.row);
                const Vector2 at = GetWindowPosition();
                p.x = static_cast<int>(at.x); p.y = static_cast<int>(at.y); p.w = GetScreenWidth(); p.h = GetScreenHeight();
                if (settings.fullscreen) { p.w = opt.width; p.h = opt.height; }
                p.focused = IsWindowFocused();
                p.track = audio.GetCurrentMusicTrack();
                p.play = asked == Asked::Solo; p.measure = measureAsked; p.bench = benchAsked; p.oldSettings = oldSettings;
                other.HandOver(p);
                handing = true;
                handFrom = GetTime();
            }
        }
        if (arrived && understudy::FrontGone()) { // Epic only knows one game at a time
            arrived = false;
            if (appState == AppState::MultiplayerMenu) net.EnsureEosInitialized(settings.playerName);
        }

        if (ctrl.fullscreenKey && !ui.IsRebindingKey()) {
            settings.fullscreen = !settings.fullscreen;
            applyFullscreen(settings.fullscreen);
            saveSettings();
        }
        ui.UpdateMusicToast(frameDt);
        hitch.Mark("entrees");
        if (!devRun) {
            blackbox::Step("preparation de la ville");
            followCity(frameDt);        hitch.Mark(job.running || !booted ? bg::progress.step.load() : "ville");
            updateBehindMenus(frameDt); hitch.Mark("decor");
            serveAsked();               hitch.Mark("partie");
        }
        const bool canTry = asked == Asked::Nothing && behindMenus == Behind::Shown && menuVeil <= 0.0f && appState != AppState::Racing && !job.running;
        if (measureAsked && canTry && !trial.On()) startTrial();
        else if (trial.On() && !canTry) { stopTrial(); measureAsked = true; } // Later, from the start
        if (benchAsked && !devRun && canTry && !trial.On() && appState == AppState::Menu) runBenchmark();
        if (ctrl.nextMusicTrack && !ui.IsRebindingKey() && appState != AppState::MultiplayerMenu) nextMusicTrack();

        // Multiplayer session: Epic tick, UDP / P2P packets and lobby events
        if (kMultiplayerEnabled && !devRun) {
            blackbox::Step("reseau");
            net.Update(frameDt);
            std::string reason;
            if (net.ConsumeDisconnectedEvent(reason)) { if (asked == Asked::Online) asked = Asked::Nothing; goToMenu(AppState::MultiplayerMenu); }
            if (net.ConsumeReturnToLobbyEvent())      { if (asked == Asked::Online) asked = Asked::Nothing; goToMenu(AppState::Lobby); }
            NetRaceConfig cfg{};
            int slot = 0;
            if (net.ConsumeRaceStartedEvent(cfg, slot)) {
                audio.PlayMenuConfirm();
                askOnline(cfg, slot);
            }
        }

        hitch.Mark("reseau");
        blackbox::Step("menus");
        bool clickSfx = false;
        bool frozen   = false; // Solo pause
        ControlInput carCtrl{};

        const bool loadingScreen = asked != Asked::Nothing; // The match starts as soon as its city is ready
        if (loadingScreen) {
            if (ctrl.menuBack && asked == Asked::Solo) { asked = Asked::Nothing; clickSfx = true; if (appState == AppState::Racing || appState == AppState::Paused || appState == AppState::Results) goToMenu(AppState::Menu); }
        } else switch (appState) {
            case AppState::Menu:
                switch (ui.UpdateMainMenu(ctrl, settings, clickSfx)) {
                    case MenuAction::OpenDeathmatch:
                        audio.PlayMenuConfirm();
                        goTo(AppState::DeathmatchMenu);
                        break;
                    case MenuAction::OpenGarage:
                        audio.PlayMenuConfirm();
                        garageFrom = AppState::Menu;
                        goTo(AppState::Garage);
                        break;
                    case MenuAction::OpenMultiplayer:
                        audio.PlayMenuConfirm();
                        net.EnsureEosInitialized(settings.playerName);
                        goTo(AppState::MultiplayerMenu);
                        break;
                    case MenuAction::SettingsChanged: if (trial.On()) stopTrial(); settingsChanged(); break;
                    case MenuAction::VoiceChanged:    saveSettings(); break;
                    case MenuAction::MeasureGraphics: measureAsked = true; break;
                    case MenuAction::Benchmark:       benchAsked = true; break;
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
                if (act == MenuAction::OpenGarage) {
                    audio.PlayMenuConfirm();
                    saveSettings();
                    garageFrom = AppState::DeathmatchMenu;
                    goTo(AppState::Garage);
                } else if (act == MenuAction::StartDeathmatch) {
                    audio.PlayMenuConfirm();
                    saveSettings();
                    askSolo();
                } else if (act == MenuAction::ReturnToMenu) {
                    saveSettings();
                    goTo(AppState::Menu);
                } else if (act == MenuAction::DmCityChanged) {
                    saveSettings();
                    if (spectate) dm.SetAmbiance(settings.dmAmbiance); // Another sky does not need another match
                } else if (act == MenuAction::SettingsChanged) {
                    saveSettings();
                }
                break;
            }

            case AppState::Garage: {
                const CarSetup   was = settings.Car();
                const DmArchetype carWas = settings.dmVehicleArchetype;
                const MenuAction act = ui.UpdateGarage(ctrl, settings, clickSfx);
                const CarSetup&  now = settings.Car();
                if (settings.dmVehicleArchetype == carWas && (now.horn != was.horn || (now.horn == kHornAnthem && now.country != was.country))) { // Heard, even when still locked
                    audio.PlayHorn(HornCode(now.Full()));
                    clickSfx = false;
                }
                if (act == MenuAction::ReturnToMenu) {
                    if (DropLockedPerks(settings, profile)) ui.ShowNotice("CHOIX ENCORE VERROUILLE : RETOUR AU CLASSIQUE", 4.0f);
                    if (GetNewPerks(profile) != 0) { profile.seenPerks |= GetUnlockedPerks(profile); if (!devRun) persistence.SaveProfile(profile); }
                    saveSettings();
                    goTo(garageFrom);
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
                            ApplyDeathmatchToProfile(profile, me.rank, me.kills, me.assists, me.buildingsCollapsed, won,
                                                     dm.GetLocalKillsWith(DmWeaponKind::Rockets), dm.GetLocalKillsWith(DmWeaponKind::HomingMissiles), me.ramKills, me.bestStreak);
                            persistence.SaveProfile(profile);
                        }
                        rollCity();
                        resultsSaved = true;
                        goTo(AppState::Results);
                    }
                }
                break;

            case AppState::Paused: {
                const bool mp = dm.IsMultiplayer();
                frozen = !mp;
                switch (ui.UpdatePauseMenu(ctrl, settings, camMode, clickSfx, mp ? &net : nullptr)) {
                    case MenuAction::VoiceChanged: saveSettings(); break;
                    case MenuAction::ResumeRace:
                        audio.PlayMenuConfirm();
                        appState = AppState::Racing;
                        break;
                    case MenuAction::RestartRace:
                        if (mp) break;
                        audio.PlayMenuConfirm();
                        rollCity();
                        askSolo();
                        break;
                    case MenuAction::SettingsChanged: if (trial.On()) stopTrial(); settingsChanged(); break;
                    case MenuAction::MeasureGraphics: measureAsked = true; break;
                    case MenuAction::NextMusicTrack:  nextMusicTrack();  break;
                    case MenuAction::ReturnToMenu:
                        rollCity();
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
                        askSolo();
                        break;

                    case MenuAction::ReturnToMenu: goToMenu(AppState::Menu); break;
                    case MenuAction::MpReturnToLobby:
                        audio.PlayMenuConfirm();
                        net.SetHostRaceConfig(settings); // The city of the next match, sent with the return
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
                        if (waiting) { ui.ShowNotice("PREMIER LANCEMENT : ENCORE QUELQUES SECONDES DE PREPARATION", 3.0f); break; }
                        saveSettings();
                        lobbyReady = true;
                        entered = (act == MenuAction::MpCreateLan) ? net.CreateLanLobby(settings) : net.CreateOnlineLobby(settings);
                        break;
                    case MenuAction::MpJoinLan:
                        if (waiting) { ui.ShowNotice("PREMIER LANCEMENT : ENCORE QUELQUES SECONDES DE PREPARATION", 3.0f); break; }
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
                } else if (act == MenuAction::MpBrowserJoin && waiting) {
                    ui.ShowNotice("PREMIER LANCEMENT : ENCORE QUELQUES SECONDES DE PREPARATION", 3.0f);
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
                    (net.GetPlayers()[mySlot].vehicle != settings.dmVehicleArchetype || ((net.GetPlayers()[mySlot].look ^ settings.FullLook()) & ~0xFFFF) != 0)) {
                    lobbyVehicleSyncTimer = 0.4f;
                    sendMyState();
                }
                switch (act) {
                    case MenuAction::VoiceChanged: saveSettings(); break;
                    case MenuAction::MpStartRace:
                        if (!net.IsHost()) break;
                        saveSettings();
                        net.SetHostRaceConfig(settings);
                        if (net.HostStartRace(static_cast<uint32_t>(GetTime() * 100000.0) ^ 0xA511E9B3u)) {
                            audio.PlayMenuConfirm();
                            askOnline(net.GetRaceConfig(), net.GetLocalSlot());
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
        if (ctrl.cutMic && !ui.IsRebindingKey() && net.GetVoiceState() != NetSession::VoiceState::None) { net.Voice().ToggleMicCut(); clickSfx = true; }
        if (clickSfx) audio.PlayMenuClick();

        hitch.Mark("menu");
        // Match behind the menus: follows the chosen city and restarts when it ends
        if (spectate && !devRun && behindMenus == Behind::Shown && !loadingScreen) {
            if (dm.IsMatchOver()) {
                behindMenus = Behind::Leaving;
            }
        }
        hitch.Mark("relance");
        const bool worldShown = !loadingScreen && (behindMenus == Behind::Shown || behindMenus == Behind::Leaving);

        const bool inMatch    = !loadingScreen && (appState == AppState::Racing || appState == AppState::Paused);
        const bool background = !inMatch;
        if (!frozen && worldShown) {
            if (opt.weapon > 0 && devRun && (opt.demo < 7 || shotClock < 1.0f)) {
                dm.GiveWeaponForTest(static_cast<DmWeaponKind>(opt.weapon % kDmWeaponKindCount), 4); // 8 = repair
            }
            if (opt.demo >= 6 && opt.demo < 28 && devRun) { // Staged shots and abilities: 7 = fires, 8 = blade, 9 = harpoon, 10 = bulldozer, 11 = cannon on a facade
                static float next = 0.0f;
                carCtrl = ControlInput{};
                if (opt.demo == 7) { carCtrl.throttle = 0.4f; carCtrl.fireSecondary = shotClock > 1.4f && shotClock > next; if (carCtrl.fireSecondary) next = shotClock + 0.9f; }
                if (opt.demo >= 8 && opt.demo <= 10) carCtrl.nitro = shotClock > 1.0f;
                if (opt.demo == 11) carCtrl.firePrimary = shotClock > 0.5f;
                static bool staged = false;
                if (!staged && shotClock > 0.9f) { staged = true; dm.StageForTest(opt.demo, city); }
            }
            blackbox::Step("simulation");
            stepMatch(frameDt, carCtrl);
            if (opt.demo == 19 && devRun && shotClock > 0.9f) dm.StageForTest(19, city); // Kept up by hand
        }
        hitch.Mark("simulation");
        // During the fight the mouse belongs to the game: it cannot leave the window, so a click never lands on another one
        const bool grab = !devRun && appState == AppState::Racing && !spectate && !dm.IsMatchOver() && IsWindowFocused() && !IsWindowMinimized();
        if (grab != IsCursorHidden()) { if (grab) DisableCursor(); else EnableCursor(); }
        // Automatic definition: only judged during a match, on the real rhythm of the screen
        if (!devRun && inMatch && !frozen && !trial.On() && IsWindowFocused()) {
            const int hz = std::max(30, GetMonitorRefreshRate(GetCurrentMonitor()));
            const int cap = settings.vsync && settings.fpsLimit > 0 ? std::min(hz, settings.fpsLimit) : settings.vsync ? hz : settings.fpsLimit;
            autoScale.Update(GetFrameTime(), static_cast<float>(settings.fpsTarget < 0 ? hz : settings.fpsTarget), static_cast<float>(cap));
        }
        renderer.SetAutoScale(devRun || settings.fpsTarget == 0 || trial.On() ? 100 : autoScale.Percent());
        if (devRun && (opt.sky >= 0.0f || opt.blackout >= 0.0f)) dm.SetSkyForTest(std::max(0.0f, opt.sky), std::max(0.0f, opt.blackout));
        dm.BeginSmoothView(accumulator / kPhysics.fixedDt);
        if (!frozen && worldShown) {
            renderer.UpdateDeathmatchCamera(frameDt, dm, city, vehicles, camMode, background,
                                            appState == AppState::Racing && ctrl.lookBack);
            if (!ctrl.lookBack) {
                const Camera3D& cam = renderer.GetCamera();
                dm.SetPlayerView(cam.position, cam.target, cam.fovy, static_cast<float>(GetScreenWidth()) / static_cast<float>(std::max(1, GetScreenHeight())));
            }
        }
        if (opt.demo > 0) { // Staged events, seen by a camera that follows them
            static int target = 0;
            if (!demoDone && opt.demo == 1) {
                const auto& bs = city.GetBuildings();
                target = (opt.look > 0 ? opt.look : 60) % static_cast<int>(bs.size());
                while (bs[static_cast<size_t>(target)].height < 30.0f) target = (target + 1) % static_cast<int>(bs.size());
            }
            if (!demoDone && (shotClock > 0.6f || opt.warp > 0.0f)) {
                demoDone = true;
                dm.EndSmoothView();
                if (opt.demo == 32) { DmCar& o = dm.GetCarsMutable()[dm.GetLocalPlayerIndex() == 0 ? 1 : 0]; const DmCar& me = dm.GetPlayer(); const Vector3 fw = me.GetForward(); dm.PlaceForTest(o.id, { me.pos.x + fw.x * 26.0f, me.pos.y, me.pos.z + fw.z * 26.0f }, me.yaw); o.alive = true; o.invulnTimer = 0.0f; dm.ApplyDamageToCar(o, 9999.0f, me.id, DmWeaponKind::Rockets, city, { 0, 0, 1 }); } // Kill effect
                else if (opt.demo == 1) city.StartCollapse(target, -1, { 0.8f, 0.6f }, 0);
                else if (opt.demo >= 28) { if (opt.weapon > 0) dm.GiveWeaponForTest(static_cast<DmWeaponKind>(opt.weapon % kDmWeaponKindCount), 1); dm.StageForTest(opt.demo, city); }
                else if (opt.demo == 2) dm.DropCraneForTest(0, 1, city);
                else if (opt.demo == 3 && opt.cam == 1) dm.StartEventForTest(DmCityEvent::StrikeTanker, city); // Golden tanker
                else if (opt.demo == 3) dm.SpawnTankerForTest(city);
                else if (opt.demo == 4) for (int k = 0; k < 8; ++k) dm.ImpaleForTest(k, dm.GetLocalPlayerIndex());
                else if (opt.demo == 12) dm.BeginCountdown();
                else if (opt.demo >= 23 && opt.demo <= 25) dm.StartEventForTest(static_cast<DmCityEvent>(opt.demo - 21), city); // 23 = convoy, 24 = earthquake, 25 = nitro
                else if (opt.demo == 13) { DmCar& c = dm.GetPlayerMutable(); c.invulnTimer = 0.0f; dm.ApplyDamageToCar(c, 9999.0f, opt.cam == 3 ? 1 : -1, DmWeaponKind::Rockets, city, { 0, 0, 1 }); }
                if (opt.demo == 26 && opt.cam == 1) dm.GetPlayerMutable().killStreak = 9; // The player is the most wanted one
                if (opt.demo == 1) { const Vector3 q = city.GetBuildings()[static_cast<size_t>(target)].center; dm.SetPlayerView({ q.x + 60.0f, q.y + 9.0f, q.z + 40.0f }, q, 60.0f, 1.777f); }
                for (float t = 0.0f; t < opt.warp; t += kPhysics.fixedDt) dm.Step(kPhysics.fixedDt, city, ControlInput{}, settings);
                dm.BeginSmoothView(1.0f);
            }
            const CityBuilding& b = city.GetBuildings()[static_cast<size_t>(target)];
            const DmCar& me = dm.GetPlayer();
            const Vector3 f = me.GetForward();
            if (opt.demo == 1) { // Down the avenue beside the fall
                const float fx = 0.8f, fz = 0.6f, far = opt.cam ? 95.0f : 78.0f, sideW = opt.cam ? 30.0f : -12.0f;
                renderer.OverrideCamera({ b.center.x + fx * far - fz * sideW, b.center.y + (opt.cam ? 40.0f : 5.0f), b.center.z + fz * far + fx * sideW }, { b.center.x + fx * 16.0f, b.center.y + 8.0f, b.center.z + fz * 16.0f });
            }
            if (opt.demo == 32) { // From the side, far enough to see the whole effect
                static Vector3 at{}, eye{}; static bool seen = false;
                if (!seen && demoDone) { seen = true; const DmCar& me = dm.GetPlayer(); const Vector3 fw = me.GetForward(); at = Vector3Add(me.pos, { fw.x * 26.0f, 7.0f, fw.z * 26.0f }); eye = Vector3Add(me.pos, { -fw.x * 6.0f, 7.0f, -fw.z * 6.0f }); }
                if (seen) renderer.OverrideCamera(eye, at);
            }
            if (opt.demo == 2 && !dm.GetBalls().empty()) {
                const CityCrane& c = city.GetCranes()[0];
                renderer.OverrideCamera(city.ToWorld(c.plan.x + (c.alongU ? -34.0f : 5.0f), c.plan.y + (c.alongU ? 5.0f : -34.0f), 4.0f), { dm.GetBalls()[0].pos.x, dm.GetBalls()[0].pos.y + 5.0f, dm.GetBalls()[0].pos.z });
            }
            if (opt.demo == 3 && opt.cam == 1 && dm.GetCarrier()) { const Vector3 g = dm.GetCarrier()->pos; renderer.OverrideCamera({ g.x + 9.0f, g.y + 5.0f, g.z + 9.0f }, { g.x, g.y + 1.8f, g.z }); }
            else if (opt.demo == 3 && dm.IsTankerActive()) renderer.OverrideCamera(Vector3Add(dm.GetTankerPos(), { 9.0f, 5.0f, 9.0f }), Vector3Add(dm.GetTankerPos(), { 0.0f, 1.8f, 0.0f }));
            if (opt.demo == 4) renderer.OverrideCamera({ me.pos.x + f.x * 7.5f + f.z * 3.5f, me.pos.y + 2.4f, me.pos.z + f.z * 7.5f - f.x * 3.5f }, { me.pos.x + f.x * 2.0f, me.pos.y + 0.9f, me.pos.z + f.z * 2.0f });
            if (opt.demo >= 6 && opt.demo < 18) {
                const float back = opt.cam == 1 ? -6.5f : 6.2f, side = opt.cam == 2 ? 0.6f : 3.6f;
                renderer.OverrideCamera({ me.pos.x - f.x * back + f.z * side, me.pos.y + 3.0f, me.pos.z - f.z * back - f.x * side }, { me.pos.x + f.x * (opt.demo > 6 ? 6.0f : 0.0f), me.pos.y + 1.2f, me.pos.z + f.z * (opt.demo > 6 ? 6.0f : 0.0f) });
            }
            if (opt.demo == 11 && opt.look > 0) renderer.OverrideCamera({ me.pos.x - f.x * 18.0f + f.z * 22.0f, me.pos.y + 20.0f, me.pos.z - f.z * 18.0f - f.x * 22.0f }, { me.pos.x + f.x * 26.0f, me.pos.y + 15.0f, me.pos.z + f.z * 26.0f });
            if (opt.demo == 13) renderer.OverrideCamera({ me.pos.x + 11.0f, me.pos.y + 4.0f, me.pos.z + 10.0f }, { me.pos.x, me.pos.y + 1.2f, me.pos.z });
            if (opt.demo == 14) { // Close look at a hazard
                const auto& eps = city.GetExplosiveProps();
                const Vector3 p = eps[static_cast<size_t>(opt.look) % eps.size()].pos;
                renderer.OverrideCamera({ p.x + 5.2f, p.y + 2.3f, p.z + 4.2f }, { p.x, p.y + 1.2f, p.z });
            }
            if (opt.demo == 15) { // Close look at a piece of street furniture
                int left = opt.look % 100, kind = opt.look / 100;
                for (const auto& lp : city.GetLightProps()) if (static_cast<int>(lp.kind) == kind && left-- == 0) {
                    renderer.OverrideCamera({ lp.pos.x + 5.0f, lp.pos.y + 2.2f, lp.pos.z + 4.6f }, { lp.pos.x, lp.pos.y + 1.1f, lp.pos.z });
                    break;
                }
            }
            if (opt.demo == 16) renderer.OverrideCamera({ me.pos.x + f.x * (opt.cam == 1 ? 3.6f : 2.2f) + f.z * 2.6f, me.pos.y + (opt.cam == 1 ? 1.9f : 0.75f), me.pos.z + f.z * (opt.cam == 1 ? 3.6f : 2.2f) - f.x * 2.6f }, { me.pos.x + f.x * 1.2f, me.pos.y + 0.55f, me.pos.z + f.z * 1.2f }); // Paint and wheels
            if (opt.demo == 17 && !city.GetStreetCables().empty()) { // Cables over a street
                const auto& c = city.GetStreetCables()[static_cast<size_t>(opt.look) % city.GetStreetCables().size()];
                renderer.OverrideCamera({ c.pos.x + 17.0f * std::sin(c.yaw), c.pos.y - 8.5f, c.pos.z + 17.0f * std::cos(c.yaw) }, { c.pos.x, c.pos.y - 3.0f, c.pos.z });
            }
            if (opt.demo == 26) { // A pad and two rivals ahead, through the normal camera
                const auto& pd = city.GetPads()[static_cast<size_t>(opt.look) % city.GetPads().size()];
                dm.PlaceCarForTest(dm.GetLocalPlayerIndex(), { pd.pos.x, pd.pos.y, pd.pos.z - 26.0f }, 0.0f);
                dm.PlaceCarForTest(1, { pd.pos.x + 7.0f, pd.pos.y, pd.pos.z + 6.0f }, 0.6f);
                dm.PlaceCarForTest(2, { pd.pos.x - 9.0f, pd.pos.y, pd.pos.z + 14.0f }, -0.5f);
                renderer.OverrideCamera({ pd.pos.x, pd.pos.y + 4.6f, pd.pos.z - 35.0f }, { pd.pos.x, pd.pos.y + 1.6f, pd.pos.z });
            }
            if (opt.demo == 22) { // Close look at a weapon pad
                auto& pd = city.GetPads()[static_cast<size_t>(opt.look) % city.GetPads().size()];
                if (opt.weapon > 0) pd.weapon = static_cast<DmWeaponKind>(opt.weapon % kDmWeaponKindCount);
                renderer.OverrideCamera({ pd.pos.x + 5.5f, pd.pos.y + 2.4f, pd.pos.z + 4.5f }, { pd.pos.x, pd.pos.y + 1.4f, pd.pos.z });
            }
            if (opt.demo == 23) for (const auto& u : dm.GetTraffic()) if (u.convoy == 2) {
                const Vector3 d{ std::sin(u.yaw), 0.0f, std::cos(u.yaw) };
                renderer.OverrideCamera({ u.pos.x + d.x * 9.0f + d.z * 6.5f, u.pos.y + 4.2f, u.pos.z + d.z * 9.0f - d.x * 6.5f }, { u.pos.x - d.x * 2.0f, u.pos.y + 1.6f, u.pos.z - d.z * 2.0f });
            }
            if (opt.demo == 28 && !dm.GetStrike().empty()) { // Orbital strike, circle --look: 0 = from the street, 1 = from above
                const Vector3 z = dm.GetStrike()[static_cast<size_t>(std::max(0, opt.look)) % dm.GetStrike().size()].pos;
                const float far = opt.cam == 1 ? 85.0f : 36.0f, up = opt.cam == 1 ? 45.0f : 4.5f;
                Vector3 eye{ z.x + far, z.y + up, z.z };
                float hd = 0.0f; int hb = -1;
                for (int k = 0; k < 24; ++k) { // From a side where nothing hides it
                    const float a = 2.0f * PI * static_cast<float>(k) / 24.0f;
                    const Vector3 e{ z.x + std::cos(a) * far, z.y + up, z.z + std::sin(a) * far };
                    if (city.BuildingAt(e, 3.0f, 1e9f) >= 0 || city.RaycastLOS(e, { z.x, z.y + 1.5f, z.z }, hd, hb)) continue;
                    eye = e;
                    break;
                }
                renderer.OverrideCamera(eye, { z.x, z.y + (opt.cam == 1 ? 14.0f : 7.0f), z.z });
            }
            if (opt.demo == 29) renderer.OverrideCamera({ me.pos.x + f.z * 7.0f - f.x * 6.0f, me.pos.y + 3.6f, me.pos.z - f.x * 7.0f - f.z * 6.0f }, { me.pos.x, me.pos.y + 1.6f, me.pos.z }); // Bomb on the roof
            if (opt.demo == 30 && !dm.GetVortices().empty()) { const Vector3 z = dm.GetVortices()[0].pos; renderer.OverrideCamera({ z.x - f.x * 30.0f + f.z * 5.0f, z.y + 9.0f, z.z - f.z * 30.0f - f.x * 5.0f }, { z.x, z.y + 2.5f, z.z }); }
            if (opt.demo == 35 && opt.cam != 0) { // Mortar: 1 = the car that fires, 2 = from above, 3 = a circle in the street
                if (opt.cam == 1) renderer.OverrideCamera({ me.pos.x - f.x * 5.0f + f.z * 6.0f, me.pos.y + 3.4f, me.pos.z - f.z * 5.0f - f.x * 6.0f }, { me.pos.x, me.pos.y + 1.8f, me.pos.z });
                if (opt.cam == 2) renderer.OverrideCamera({ me.pos.x - f.x * 60.0f, me.pos.y + 95.0f, me.pos.z - f.z * 60.0f }, { me.pos.x + f.x * 30.0f, me.pos.y + 20.0f, me.pos.z + f.z * 30.0f });
                if (opt.cam == 3) for (const auto& pr : dm.GetProjectiles()) if (pr.picked) {
                    const Vector3 z = pr.goal;
                    Vector3 eye{ z.x + 24.0f, z.y + 9.0f, z.z };
                    float hd = 0.0f; int hb = -1;
                    for (int k = 0; k < 24; ++k) {
                        const float a = 2.0f * PI * static_cast<float>(k) / 24.0f;
                        const Vector3 e{ z.x + std::cos(a) * 24.0f, z.y + 9.0f, z.z + std::sin(a) * 24.0f };
                        if (city.BuildingAt(e, 3.0f, 1e9f) >= 0 || city.RaycastLOS(e, { z.x, z.y + 1.5f, z.z }, hd, hb)) continue;
                        eye = e;
                        break;
                    }
                    renderer.OverrideCamera(eye, { z.x, z.y + 4.0f, z.z });
                    break;
                }
            }
            if (opt.demo == 24) {
                const Vector3 q = dm.GetQuakePos();
                renderer.OverrideCamera({ q.x + 120.0f, q.y + 75.0f, q.z + 120.0f }, { q.x, q.y + 8.0f, q.z });
            }
            if (opt.demo == 5) {
                const DmPedestrian& p = dm.GetPeds()[static_cast<size_t>(opt.weapon > 0 ? opt.weapon : 0)];
                renderer.OverrideCamera({ p.pos.x + 2.3f * std::sin(p.yaw + 0.7f), p.pos.y + 1.6f, p.pos.z + 2.3f * std::cos(p.yaw + 0.7f) }, { p.pos.x, p.pos.y + 1.1f, p.pos.z });
            }
        }
        if (opt.hasView) { // Goes first, over the camera of the staged event
            if (opt.planView) renderer.OverrideCamera(city.ToWorld(opt.view[0], opt.view[2], opt.view[1]), city.ToWorld(opt.view[3], opt.view[5], opt.view[4]));
            else renderer.OverrideCamera({ opt.view[0], opt.view[1], opt.view[2] }, { opt.view[3], opt.view[4], opt.view[5] });
        }
        if (opt.demo > 0) dm.SetPlayerView(renderer.GetCamera().position, renderer.GetCamera().target, renderer.GetCamera().fovy, 1.777f); // Effects are made around the camera
        renderer.SetGrey(background || !worldShown ? 0.0f : HudAndMenus::GreyAmount(dm));
        if (!frozen) blood.Update(frameDt, dm, settings.showBlood && inMatch);
        hitch.Mark("camera");
        blackbox::Step("son et voix");
        if (kMultiplayerEnabled && !devRun) updateVoice(frameDt, ctrl, inMatch && !spectate && dm.IsMultiplayer());
        audio.UpdateDeathmatch(dm, renderer.GetCamera(), settings, musicContext(), frameDt, inMatch, appState == AppState::Paused, net.Voice().KillPartner() >= 0);
        hitch.Mark("son");

        // --- Draw
        tellBox(inMatch);
        blackbox::Step("debut du dessin");
        BeginDrawing();
        if (IsWindowMinimized() || GetScreenWidth() <= 0 || GetScreenHeight() <= 0) {
            EndDrawing();
            dm.EndSmoothView();
            continue;
        }
        ClearBackground(BLACK);
        const float cityDone = bg::progress.done * 0.98f;
        const char* cityStep = bg::progress.step;
        const DmCity shownCity = job.running || job.ready ? job.city : settings.dmCity;
        if (worldShown) { if (!noWorld) renderer.DrawDeathmatchWorld(dm, city, vehicles, trial.On() ? trial.tried : settings, camMode, background); }
        else if (!loadingScreen && behindMenus == Behind::None) ui.DrawCityBackdrop(static_cast<int>(settings.dmCity), booted ? 0.35f + 0.65f * cityDone : 0.35f * cityDone);
        hitch.Mark("monde");
        blackbox::Draw("interface");
        if (!loadingScreen && background && menuVeil > 0.0f) DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, menuVeil));
        if (loadingScreen) {
            // While the game itself is starting, the shaders come first and the city after
            const float part = !booted ? 0.35f * cityDone : (city.IsGpuReady() ? cityDone : 0.35f + 0.65f * cityDone);
            if (!booted || job.running) loadShown = std::max(loadShown, part);
            ui.DrawLoadingScreen(static_cast<int>(askedSettings().dmCity), cityStep, loadShown, asked == Asked::Solo);
        } else {
        if ((appState == AppState::DeathmatchMenu || appState == AppState::Garage) && booted && !noWorld) renderer.DrawGarage(vehicles, settings.dmVehicleArchetype, settings.FullLook(), shotMode ? opt.shotAt * 8.0f : static_cast<float>(GetTime()));
        hitch.Mark("garage");
        switch (appState) {
            case AppState::Menu:            ui.DrawMainMenu(settings, profile); break;
            case AppState::DeathmatchMenu:  ui.DrawDeathmatchMenu(settings, input.IsGamepadConnected(), renderer.GetGarageTexture(), profile); break;
            case AppState::Garage:          ui.DrawGarage(settings, renderer.GetGarageTexture(), profile); break;
            case AppState::MultiplayerMenu: ui.DrawMultiplayerMenu(settings, net); break;
            case AppState::ServerBrowser:   ui.DrawServerBrowser(net); break;
            case AppState::Lobby:           ui.DrawLobbyMenu(settings, net); break;
            case AppState::Results:         ui.DrawDeathmatchResults(dm, profile, net.IsHost()); break;
            case AppState::Racing:
            case AppState::Paused: {
                blood.Draw(1.0f - 0.6f * HudAndMenus::GreyAmount(dm));
                if ((opt.hasView || opt.demo > 0) && opt.screen == "none") break;
                Settings hudSet = settings;
                hudSet.dmFunctionalDamage = dmSettings.dmFunctionalDamage;
                ui.showScores = ctrl.showScores || (devRun && opt.demo == 22);
                ui.DrawDeathmatchHUD(dm, city, hudSet, renderer.GetCamera(), input.IsGamepadConnected(),
                                     renderer.GetMirrorTexture(), dm.IsMultiplayer() ? &net : nullptr);
                if (!devRun && dm.IsMultiplayer()) ui.DrawVoiceStatus(settings, net, true);
                else if (devRun && opt.voice == 3) ui.DrawVoiceStatus(settings, net, true);
                if (appState == AppState::Paused) ui.DrawPauseMenu(settings, camMode, dm.IsMultiplayer() ? &net : nullptr);
                break;
            }
        }
        if (background && !devRun) { // Small bar in the corner of the menus, a little longer than the work itself
            const bool busy = !booted || job.running || job.ready || !city.IsGpuReady();
            const float whole = !booted ? 0.35f * cityDone : (city.IsGpuReady() ? cityDone : 0.35f + 0.65f * cityDone);
            loadBar = busy ? 1.4f : std::max(0.0f, loadBar - frameDt);
            ui.DrawCityLoading(static_cast<int>(busy ? shownCity : settings.dmCity), cityStep, !busy ? 1.0f : whole, std::min(1.0f, loadBar * 2.5f));
        }
        }
        if (!devRun && !(inMatch && dm.IsMultiplayer())) ui.DrawVoiceStatus(settings, net, false); // An open microphone is shown on every screen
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
        hitch.Mark("interface");
        rlDrawRenderBatchActive(); // EndDrawing would do it: the interface is counted apart from the wait for the screen
        blackbox::Draw("affichage a l'ecran");
        EndDrawing();
        blackbox::Step("fin de l'image");
        if (revealIn > 0 && --revealIn == 0) { // Its picture is ready: over the first game, which then closes
            ClearWindowState(FLAG_WINDOW_HIDDEN);

            if (takeFocus) SetWindowFocused();
            understudy::SetShown();
        }
        hitch.Mark("affichage");
        if (!devRun && !menuSeen) { menuSeen = true; TraceLog(LOG_INFO, "[LOAD] premier menu : %.0f ms apres l'ouverture de la fenetre", GetTime() * 1000.0); }
        if (trial.On()) stepTrial();
        hitch.End(loadingScreen ? "chargement" : inMatch ? "partie" : "menus", inMatch ? 40.0f : 20.0f);
        dm.EndSmoothView();
        if (worldShown && !devRun && firstFrames < 30) { // Said once: the cost of the first pictures of the world on this machine
            worstFirst = std::max(worstFirst, GetFrameTime());
            if (++firstFrames == 30) TraceLog(LOG_INFO, "[LOAD] premieres images de la ville : au pire %.0f ms", worstFirst * 1000.0f);
        }

        if (smokeTest && stageFrames == kRenderStageWarmup) stageStart = GetTime();
        if (smokeTest && ++stageFrames >= kRenderStageFrames) {
            TraceLog(LOG_INFO, "[RENDER-TEST] %s : %.0f FPS [OK]", kRenderStages[stage].name,
                     static_cast<double>(stageFrames - 1 - kRenderStageWarmup) / std::max(0.001, GetTime() - stageStart));
            if (++stage >= kRenderStageCount) break;
            beginStage(stage);
        }
    }

    if (handed) SetWindowState(FLAG_WINDOW_HIDDEN);
    blackbox::Step("fermeture du jeu");
    blackbox::Close(); // The player has left: what follows may take a while
    if (!devRun || !second) { net.Shutdown(); audio.Shutdown(); }
    if (!booted || job.running) SetWindowState(FLAG_WINDOW_HIDDEN); // Already closed for the player
    bg::Cancel(true);
    if (setting.valid()) setting.wait();
    endBoot();
    if (allPrepared && !devRun) NotePrepared(persistence.GetSavesDir(), card, 0); // Only now: the driver writes its work when the game closes
    hitch.Close();
    while (job.running) { bg::Pump(0.05); pollCityJob(); }
    job.next.Unload();
    blood.Shutdown();
    renderer.Shutdown();
    vehicles.Unload();
    city.Unload();
    CloseWindow();
    return exitCode;
}
