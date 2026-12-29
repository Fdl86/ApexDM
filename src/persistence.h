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
    void LoadProfile(PlayerProfile& outProfile) const;
    void SaveProfile(const PlayerProfile& profile) const;

    const std::string& GetSavesDir() const { return savesDir_; }

private:
    std::string savesDir_;
    void EnsureDir() const;
};

} // namespace game
