#include "persistence.h"
#include "raylib.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;

namespace game {

void Persistence::Init() {
    const char* appDir = GetApplicationDirectory();
    fs::path basePath = (appDir && appDir[0] != '\0') ? fs::path(appDir) : fs::current_path();
    fs::path savePath = basePath / "saves";
    savesDir_ = savePath.string();
    EnsureDir();
}

void Persistence::InitInDir(const std::string& customSavesDir) {
    savesDir_ = customSavesDir;
    EnsureDir();
}

void Persistence::EnsureDir() const {
    std::error_code ec;
    fs::create_directories(savesDir_, ec);
}

static std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static float ParseFiniteFloat(const std::string& s, float fallback) {
    char* endPtr = nullptr;
    float v = std::strtof(s.c_str(), &endPtr);
    if (endPtr == s.c_str() || !std::isfinite(v)) return fallback;
    return v;
}

static bool WriteTextFileAtomic(const fs::path& target, const std::string& content) {
    fs::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out.good()) return false;
    }
    std::error_code ec;
    fs::rename(tmp, target, ec);
    if (ec) {
        std::error_code ec2;
        fs::remove(target, ec2);
        ec.clear();
        fs::rename(tmp, target, ec);
        if (ec) {
            fs::remove(tmp, ec2);
            return false;
        }
    }
    return true;
}

namespace {
// Files are written by their own thread: an antivirus or a slow disk must not hold a menu. Only the last version of each file counts
class Writer {
public:
    ~Writer() {
        { std::lock_guard<std::mutex> l(lock_); stop_ = true; }
        wake_.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    void Put(const fs::path& path, std::string content) {
        std::lock_guard<std::mutex> l(lock_);
        waiting_[path] = std::move(content);
        if (!thread_.joinable()) thread_ = std::thread([this] { Run(); });
        wake_.notify_all();
    }
    void Flush() {
        std::unique_lock<std::mutex> l(lock_);
        done_.wait(l, [&] { return waiting_.empty() && !busy_; });
    }

private:
    void Run() {
        std::unique_lock<std::mutex> l(lock_);
        while (true) {
            wake_.wait(l, [&] { return stop_ || !waiting_.empty(); });
            if (waiting_.empty()) return;
            auto job = waiting_.extract(waiting_.begin());
            busy_ = true;
            l.unlock();
            std::error_code ec;
            fs::create_directories(job.key().parent_path(), ec);
            WriteTextFileAtomic(job.key(), job.mapped());
            l.lock();
            busy_ = false;
            done_.notify_all();
        }
    }
    std::mutex                      lock_;
    std::condition_variable         wake_, done_;
    std::map<fs::path, std::string> waiting_;
    std::thread                     thread_;
    bool                            stop_ = false, busy_ = false;
} gWriter;
} // namespace

void Persistence::Flush() { gWriter.Flush(); }

void Persistence::LoadSettings(Settings& s) const {
    gWriter.Flush();
    fs::path path = fs::path(savesDir_) / "config.ini";
    std::ifstream in(path);
    if (!in.is_open()) return;

    std::string line;
    bool hasAntiAliasing = false;
    bool hasBinds = false;
    int  controlsRev = 1;
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = Trim(line.substr(0, eq));
        std::string val = Trim(line.substr(eq + 1));
        if (key.empty() || key[0] == '#') continue;

        int iv = std::atoi(val.c_str());
        if (key == "speedUnit") s.speedUnit  = (iv == 0) ? SpeedUnit::KMH : SpeedUnit::MPH;
        else if (key == "difficulty") s.difficulty = static_cast<AIDifficulty>(std::clamp(iv, 0, 2));
        else if (key == "masterVolume") s.masterVolume = std::clamp(iv, 0, 100);
        else if (key == "musicVolume")  s.musicVolume  = std::clamp(iv, 0, 100);
        else if (key == "musicMode")    s.musicMode    = static_cast<MusicMode>(std::clamp(iv, 0, kMusicModeCount - 1));
        else if (key == "musicTrackIndex") s.musicTrackIndex = std::clamp(iv, 0, kMusicTrackCount - 1);
        else if (key == "muted")   s.muted        = (iv != 0);
        else if (key == "voiceMode")    s.voiceMode    = static_cast<VoiceMode>(std::clamp(iv, 0, 2));
        else if (key == "voiceConsent") s.voiceConsent = std::clamp(iv, 0, 2);
        else if (key == "voiceOnKill")  s.voiceOnKill  = (iv != 0);
        else if (key == "voiceVolume")  s.voiceVolume  = std::clamp(iv, 0, 100);
        else if (key == "voiceSensitivity") s.voiceSensitivity = std::clamp(iv, 0, 100);
        else if (key == "fullscreen") s.fullscreen = (iv != 0);
        else if (key == "cameraMode") s.cameraMode = static_cast<CameraMode>(std::clamp(iv, 0, kCameraModeCount - 1));
        else if (key == "visualQuality") s.visualQuality = (iv == 0) ? VisualQuality::Standard : VisualQuality::Realistic;
        else if (key == "celShading") s.celShading = (iv != 0);
        else if (key == "inkOutlines") s.inkOutlines = (iv != 0);
        else if (key == "postProcessing") s.postProcessing = (iv != 0);
        else if (key == "antialiasing") {
            s.antialiasing = static_cast<AntiAliasing>(std::clamp(iv, 0, kAntiAliasingCount - 1));
            hasAntiAliasing = true;
        }
        else if (key == "fxaa" && !hasAntiAliasing) {
            // Legacy key (v1.4.2): 1 = FXAA, 0 = OFF
            s.antialiasing = (iv != 0) ? AntiAliasing::FXAA : AntiAliasing::Off;
        }
        else if (key == "chaseRearviewMirror") s.chaseRearviewMirror = (iv != 0);
        else if (key == "proximityRadar")      s.proximityRadar      = (iv != 0);
        else if (key == "kbSteerSensitivity")  s.kbSteerSensitivity  = std::clamp(ParseFiniteFloat(val, s.kbSteerSensitivity), kControls.kbSteerSensMin, kControls.kbSteerSensMax);
        else if (key == "gpSteerSensitivity")  s.gpSteerSensitivity  = std::clamp(ParseFiniteFloat(val, s.gpSteerSensitivity), kControls.gpSteerSensMin, kControls.gpSteerSensMax);
        else if (key == "gpStickDeadzone")     s.gpStickDeadzone     = std::clamp(ParseFiniteFloat(val, s.gpStickDeadzone),    kControls.gpDeadzoneMin,  kControls.gpDeadzoneMax);
        else if (key == "controlsRev") controlsRev = iv;
        // Versions before 3.6 only had these three keys
        else if (key == "keyCamera"    && !hasBinds) AssignBinding(s, static_cast<int>(GameAction::Camera), 0, iv);
        else if (key == "keyHandbrake" && !hasBinds) AssignBinding(s, static_cast<int>(GameAction::Handbrake), 0, iv);
        else if (key == "keyReset"     && !hasBinds) AssignBinding(s, static_cast<int>(GameAction::Reset), 0, iv);
        else if (key.rfind("bind_", 0) == 0) {
            if (!hasBinds) for (ControlBinding& b : s.binds) b = ControlBinding{}; // The file lists them all
            hasBinds = true;
            for (int a = 0; a < kActionCount; ++a) {
                if (key.compare(5, std::string::npos, kActions[a].id) != 0) continue;
                int code[3] = {};
                std::sscanf(val.c_str(), "%d,%d,%d", &code[0], &code[1], &code[2]);
                for (int c = 0; c < 3; ++c) AssignBinding(s, a, c, code[c]);
            }
        }
        else if (key == "reflections")  s.reflections  = std::clamp(iv, 0, 2);
        else if (key == "shadows")      s.shadows      = std::clamp(iv, 0, 2);
        else if (key == "cityDetail")   s.cityDetail   = std::clamp(iv, 0, 3);
        else if (key == "renderScale")  s.renderScale  = std::clamp(iv, kGfx.scaleMin, 100);
        else if (key == "lightMode")    s.lightMode    = (iv != 0);
        else if (key == "steadyImage")  s.steadyImage  = (iv != 0);
        else if (key == "autoScale")    { if (iv != 0) s.fpsTarget = -1; } // Up to 3.8.1
        else if (key == "fpsTarget")    s.fpsTarget    = std::find(std::begin(kFpsTargets), std::end(kFpsTargets), iv) != std::end(kFpsTargets) ? iv : 0;
        // Up to 3.10 there was only one look: the three vehicles get it
        else if (key == "playerSpikes") { for (CarSetup& c : s.garage) c.spikes = (iv != 0); }
        else if (key == "playerPaint")  { for (CarSetup& c : s.garage) c.paint  = std::clamp(iv, 0, kPaintCount - 1); }
        else if (key == "playerHorn")   { for (CarSetup& c : s.garage) c.horn   = std::clamp(iv, 0, kHornCount - 1); }
        else if (key == "playerKillFx") { for (CarSetup& c : s.garage) c.killFx = std::clamp(iv, 0, kKillFxCount - 1); }
        else if (key == "playerBody")   { for (CarSetup& c : s.garage) c.body   = std::clamp(iv, 0, kLookBodyCount - 1); }
        else if (key == "playerLook")   { for (CarSetup& c : s.garage) c.look   = std::clamp(iv, 0, 65535); }
        else if (key.size() == 7 && key.rfind("garage", 0) == 0 && key[6] >= '0' && key[6] < '0' + kDmArchetypeCount) {
            CarSetup c{};
            int spikes = 1;
            if (std::sscanf(val.c_str(), "%d,%d,%d,%d,%d,%d,%d,%d", &c.look, &c.body, &c.paint, &c.horn, &c.killFx, &c.accessory, &c.country, &spikes) == 8) {
                c.look      = std::clamp(c.look, 0, 65535);                c.body    = std::clamp(c.body, 0, kLookBodyCount - 1);
                c.paint     = std::clamp(c.paint, 0, kPaintCount - 1);     c.horn    = std::clamp(c.horn, 0, kHornCount - 1);
                c.killFx    = std::clamp(c.killFx, 0, kKillFxCount - 1);   c.country = std::clamp(c.country, 0, kCountryCount - 1);
                c.accessory = std::clamp(c.accessory, 0, kAccessoryCount - 1); c.spikes = spikes != 0;
                s.garage[key[6] - '0'] = c;
            }
        }
        else if (key == "blood")        s.showBlood    = (iv != 0); // "showBlood", off by default up to 3.8.1, is no longer read
        else if (key == "autoUpdate")   s.autoUpdate   = (iv != 0);

        else if (key == "showDriverNames") s.showDriverNames = (iv != 0);
        else if (key == "showFps")         s.showFps         = (iv != 0);
        else if (key == "vsync")           s.vsync           = (iv != 0);
        else if (key == "fpsLimit") {
            s.fpsLimit = (iv == 0 || iv == 60 || iv == 120 || iv == 144 || iv == 240) ? iv : 120;
        }
        else if (key == "playerName" && !val.empty()) {
            std::snprintf(s.playerName, sizeof(s.playerName), "%s", val.c_str());
        } else if (key == "lastRoomCode") {
            std::snprintf(s.lastRoomCode, sizeof(s.lastRoomCode), "%s", val.c_str());
        } else if (key == "lastLanIp" && !val.empty()) {
            std::snprintf(s.lastLanIp, sizeof(s.lastLanIp), "%s", val.c_str());
        } else if (key == "dmFormat")           s.dmFormat           = static_cast<DmWinFormat>(std::clamp(iv, 0, kDmWinFormatCount - 1));
        else if (key == "dmTimeLimitSec")     s.dmTimeLimitSec     = (iv == 180 || iv == 480) ? iv : 300;
        else if (key == "dmKillLimit")        s.dmKillLimit        = (iv == 10 || iv == 25) ? iv : 15;
        else if (key == "dmBotCount")         s.dmBotCount         = (iv == 6 || iv == 8 || iv == 12) ? iv : 10;
        else if (key == "dmCitySeed")         s.dmCitySeed         = static_cast<uint32_t>(std::clamp(iv, 1, 99999));

        else if (key == "dmCity")             s.dmCity             = static_cast<DmCity>(std::clamp(iv, 0, kDmCityCount - 1));
        else if (key == "dmAmbiance")         s.dmAmbiance         = static_cast<DmAmbiance>(std::clamp(iv, 0, kDmAmbianceCount - 1));
        else if (key == "dmVehicleArchetype") s.dmVehicleArchetype = static_cast<DmArchetype>(std::clamp(iv, 0, kDmArchetypeCount - 1));
        else if (key == "dmFunctionalDamage") s.dmFunctionalDamage = (iv != 0);
    }

    // Since 3.8 reset is automatic and the next track is in the pause menu: their former default keys are released, a chosen key is kept
    if (controlsRev < 2) {
        const struct { GameAction act; int key, pad; } old[2] = {
            { GameAction::Reset, KEY_R, kPadCode + GAMEPAD_BUTTON_MIDDLE_LEFT }, { GameAction::NextTrack, KEY_N, 0 } };
        for (const auto& o : old) {
            ControlBinding& b = s.binds[static_cast<int>(o.act)];
            for (int& k : b.key) if (k == o.key) k = 0;
            if (b.pad == o.pad) b.pad = 0;
        }
    }
    // 3.8.0 had automatic flares without a key: they get their default ones back, unless these are used for something else
    if (controlsRev < 3) {
        ControlBinding& f = s.binds[static_cast<int>(GameAction::Flares)];
        const ControlBinding& def = kActions[static_cast<int>(GameAction::Flares)].def;
        auto used = [&](int code) {
            for (const ControlBinding& b : s.binds) if (b.key[0] == code || b.key[1] == code || b.pad == code) return true;
            return false;
        };
        if (f.key[0] == 0 && f.key[1] == 0 && !used(def.key[0])) f.key[0] = def.key[0];
        if (f.pad == 0 && !used(def.pad)) f.pad = def.pad;
    }
    // The table of scores got its key after 3.8.1, the horn after 3.9.0, the voice after both: same rule
    if (hasBinds) for (const auto& late : { std::pair<GameAction, int>{ GameAction::Scores, 4 }, { GameAction::Horn, 5 }, { GameAction::Talk, 6 }, { GameAction::CutMic, 6 } }) {
        if (controlsRev >= late.second) continue;
        ControlBinding& t = s.binds[static_cast<int>(late.first)];
        const ControlBinding& def = kActions[static_cast<int>(late.first)].def;
        auto used = [&](int code) {
            for (const ControlBinding& b : s.binds) if (b.key[0] == code || b.key[1] == code || b.pad == code) return true;
            return false;
        };
        if (!used(def.key[0])) t.key[0] = def.key[0];
        if (def.pad && !used(def.pad)) t.pad = def.pad;
    }
    EnforceStyleRules(s);
}

bool Persistence::HasSettings() const {
    std::error_code ec;
    return fs::exists(fs::path(savesDir_) / "config.ini", ec);
}

bool Persistence::SettingsAreOld() const {
    std::ifstream in(fs::path(savesDir_) / "config.ini");
    if (!in) return false;
    for (std::string line; std::getline(in, line);) if (line.rfind("fpsTarget=", 0) == 0) return false;
    return true;
}

void Persistence::SaveSettings(const Settings& s) const {
    Settings clean = s;
    EnforceStyleRules(clean);
    fs::path path = fs::path(savesDir_) / "config.ini";
    std::ostringstream out;

    out << "# APEX DEATHMATCH - Configuration locale\n";
    out << "speedUnit="    << static_cast<int>(clean.speedUnit) << "\n";
    out << "difficulty="   << static_cast<int>(clean.difficulty) << "\n";
    out << "masterVolume="    << clean.masterVolume << "\n";
    out << "musicVolume="     << clean.musicVolume << "\n";
    out << "musicMode="       << static_cast<int>(clean.musicMode) << "\n";
    out << "musicTrackIndex=" << clean.musicTrackIndex << "\n";
    out << "muted="           << (clean.muted ? 1 : 0) << "\n";
    out << "voiceMode="       << static_cast<int>(clean.voiceMode) << "\n";
    out << "voiceConsent="    << clean.voiceConsent << "\n";
    out << "voiceOnKill="     << (clean.voiceOnKill ? 1 : 0) << "\n";
    out << "voiceVolume="     << clean.voiceVolume << "\n";
    out << "voiceSensitivity=" << clean.voiceSensitivity << "\n";
    out << "fullscreen="    << (clean.fullscreen ? 1 : 0) << "\n";
    out << "cameraMode="    << static_cast<int>(clean.cameraMode) << "\n";
    out << "visualQuality=" << static_cast<int>(clean.visualQuality) << "\n";
    out << "celShading="    << (clean.celShading ? 1 : 0) << "\n";
    out << "inkOutlines="   << (clean.inkOutlines ? 1 : 0) << "\n";
    out << "postProcessing=" << (clean.postProcessing ? 1 : 0) << "\n";
    out << "antialiasing="  << static_cast<int>(clean.antialiasing) << "\n";
    out << "chaseRearviewMirror=" << (clean.chaseRearviewMirror ? 1 : 0) << "\n";
    out << "proximityRadar="      << (clean.proximityRadar ? 1 : 0) << "\n";
    out << "kbSteerSensitivity="  << clean.kbSteerSensitivity << "\n";
    out << "gpSteerSensitivity="  << clean.gpSteerSensitivity << "\n";
    out << "gpStickDeadzone="     << clean.gpStickDeadzone << "\n";
    out << "controlsRev=6\n";
    for (int a = 0; a < kActionCount; ++a) {
        const ControlBinding& b = clean.binds[a];
        out << "bind_" << kActions[a].id << "=" << b.key[0] << "," << b.key[1] << "," << b.pad << "\n";
    }
    out << "reflections="  << clean.reflections << "\n";
    out << "shadows="      << clean.shadows << "\n";
    out << "cityDetail="   << clean.cityDetail << "\n";
    out << "renderScale="  << clean.renderScale << "\n";
    out << "lightMode="    << (clean.lightMode ? 1 : 0) << "\n";
    out << "steadyImage="  << (clean.steadyImage ? 1 : 0) << "\n";
    out << "fpsTarget="    << clean.fpsTarget << "\n";
    for (int i = 0; i < kDmArchetypeCount; ++i) { // Style, body, paint, horn, kill effect, accessory, country, spikes
        const CarSetup& c = clean.garage[i];
        out << "garage" << i << "=" << c.look << "," << c.body << "," << c.paint << "," << c.horn << "," << c.killFx << "," << c.accessory << "," << c.country << "," << (c.spikes ? 1 : 0) << "\n";
    }
    out << "blood="        << (clean.showBlood ? 1 : 0) << "\n";
    out << "autoUpdate="   << (clean.autoUpdate ? 1 : 0) << "\n";

    out << "showDriverNames=" << (clean.showDriverNames ? 1 : 0) << "\n";
    out << "showFps="         << (clean.showFps ? 1 : 0) << "\n";
    out << "vsync="           << (clean.vsync ? 1 : 0) << "\n";
    out << "fpsLimit="        << clean.fpsLimit << "\n";
    out << "playerName="    << clean.playerName << "\n";
    out << "lastRoomCode="  << clean.lastRoomCode << "\n";
    out << "lastLanIp="     << clean.lastLanIp << "\n";
    out << "dmFormat="           << static_cast<int>(clean.dmFormat) << "\n";
    out << "dmTimeLimitSec="     << clean.dmTimeLimitSec << "\n";
    out << "dmKillLimit="        << clean.dmKillLimit << "\n";
    out << "dmBotCount="         << clean.dmBotCount << "\n";
    out << "dmCitySeed="         << clean.dmCitySeed << "\n";

    out << "dmCity="             << static_cast<int>(clean.dmCity) << "\n";
    out << "dmAmbiance="         << static_cast<int>(clean.dmAmbiance) << "\n";
    out << "dmVehicleArchetype=" << static_cast<int>(clean.dmVehicleArchetype) << "\n";
    out << "dmFunctionalDamage=" << (clean.dmFunctionalDamage ? 1 : 0) << "\n";
    gWriter.Put(path, out.str());
}

// The profile has its own file: profile.ini (statistics of the original racing game) is only read, never rewritten
void Persistence::SaveProfile(const PlayerProfile& p) const {
    std::ostringstream out;
    out << "# APEX DEATHMATCH - Profil local\n";
    out << "xp="      << p.xp << "\n";
    out << "matches=" << p.matches << "\n";
    out << "wins="    << p.wins << "\n";
    out << "kills="   << p.kills << "\n";
    out << "buildings="    << p.buildings << "\n";
    out << "rocketKills="  << p.rocketKills << "\n";
    out << "missileKills=" << p.missileKills << "\n";
    out << "ramKills="     << p.ramKills << "\n";
    out << "bestStreak="   << p.bestStreak << "\n";
    out << "seen="         << p.seenPerks << "\n";
    gWriter.Put(fs::path(savesDir_) / "pilot.ini", out.str());
}

void Persistence::LoadProfile(PlayerProfile& p) const {
    gWriter.Flush();
    p = PlayerProfile{};
    std::ifstream in(fs::path(savesDir_) / "pilot.ini");
    const bool legacy = !in.is_open();
    if (legacy) in.open(fs::path(savesDir_) / "profile.ini");
    if (!in.is_open()) return;

    p.seenPerks = kPerksBefore311; // What came with 3.11 is new for an older profile
    std::string line;
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = Trim(line.substr(0, eq));
        const int iv = std::max(0, std::atoi(Trim(line.substr(eq + 1)).c_str()));
        if (key == "seen") { p.seenPerks = std::strtoull(line.c_str() + eq + 1, nullptr, 10); continue; }
        if (key == "xp")           p.xp = iv;
        else if (legacy)           continue; // Only the experience is carried over
        else if (key == "matches") p.matches = iv;
        else if (key == "wins")    p.wins = iv;
        else if (key == "kills")   p.kills = iv;
        else if (key == "buildings")    p.buildings = iv;
        else if (key == "rocketKills")  p.rocketKills = iv;
        else if (key == "missileKills") p.missileKills = iv;
        else if (key == "ramKills")     p.ramKills = iv;
        else if (key == "bestStreak")   p.bestStreak = iv;
    }
}

} // namespace game
