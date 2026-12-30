#pragma once

// Automatic update from the public GitHub releases: checked when the game starts, installed in the game folder only.

#include <atomic>
#include <memory>
#include <string>

namespace game {

inline constexpr int kTexturePack = 1; // Number in textures\pack.txt. Raised when the files change: every PC downloads them again

struct GameVersion {
    int n[4] = { 0, 0, 0, 0 }; // Major, minor, patch, build number given by GitHub (0 = compiled on this PC)
};

// "3.7.0.12", "v3.7.0" ... : false when the text is anything else
bool        ParseGameVersion(const std::string& text, GameVersion& out);
// Strictly newer only. A game compiled on this PC counts as newer than every release with the same first three numbers
bool        IsNewerVersion(const GameVersion& online, const GameVersion& local);
const char* GameVersionText(); // Shown in the menu and by --version
bool        TestUpdateRules(); // Versions and archive reader, no network

enum class UpdateState : int { Off, Checking, UpToDate, Available, Downloading, Ready, Failed };

class Updater {
public:
    // testUrl: local web server of the automatic test (http://127.0.0.1 only), empty in normal use
    void Start(const std::string& testUrl);
    UpdateState GetState() const;
    float       GetProgress() const;   // 0..1 while downloading
    std::string GetOnlineVersion() const;
    std::string GetError() const;
    void Download();                   // In the background, once Available
    void Cancel();
    bool InstallAndRelaunch(int argc, char** argv); // Once Ready. True: the new game is running, this one must close
    static void Cleanup();             // Removes the previous version once this one has proved that it runs

private:
    struct Shared;
    std::shared_ptr<Shared> s_;        // Also held by the background thread: the game can close at any time
};

// Photographed surfaces, too heavy for the update package: downloaded apart from the same release, once, into textures\ next to the game.
// Without them the game computes its own surfaces, as before 3.9.0
class TexturePack {
public:
    enum class State : int { Idle, Working, Done, Failed };
    static bool Installed();
    void  Start(const std::string& testUrl); // In the background. Goes on whatever the screen shown
    State GetState() const;
    float GetProgress() const;
    std::string GetError() const;

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
};

} // namespace game
