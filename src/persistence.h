#pragma once

#include "config.h"
#include "profile.h"
#include <string>

namespace game {

// 100% local persistence inside "<exe_dir>/saves/" (never %APPDATA% or registry).
class Persistence {
public:
    void Init();
    void InitInDir(const std::string& customSavesDir);
    void LoadSettings(Settings& outSettings) const;
    void SaveSettings(const Settings& settings) const;
    bool HasSettings() const; // false at the very first launch
    bool SettingsAreOld() const; // Written before 3.9.0: the realistic picture was not measured on this PC
    void LoadProfile(PlayerProfile& outProfile) const;
    void SaveProfile(const PlayerProfile& profile) const;

    static void Flush(); // Waits until everything saved so far is on the disk

    const std::string& GetSavesDir() const { return savesDir_; }

private:
    std::string savesDir_;
    void EnsureDir() const;
};

} // namespace game
