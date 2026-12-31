#pragma once

#include "config.h"
#include <cstdint>
#include <string>

namespace game {

// Local pilot profile: experience, level and career totals
struct PlayerProfile {
    int  xp      = 0;
    int  matches = 0;
    int  wins    = 0;
    int  kills   = 0;

    // Careers behind the challenges
    int  buildings    = 0;
    int  rocketKills  = 0;
    int  missileKills = 0;
    int  ramKills     = 0;
    int  bestStreak   = 0;

    uint64_t seenPerks = 0;   // Lines of the table already shown in the Garage

    // Summary of the last match (not saved)
    uint64_t lastUnlocks = 0; // Bit n = n-th line of the table of unlocks
    int  lastXpEarned = 0;
    bool lastLevelUp  = false;
};

int         GetXpForLevel(int level);
int         GetDriverLevel(int xp);
const char* GetDriverRankTitle(int level);

// Adds the experience of a finished match and returns the amount earned
int ApplyDeathmatchToProfile(PlayerProfile& prof, int rank, int kills, int assists,
                             int buildings, int awardsWon, int rocketKills = 0, int missileKills = 0,
                             int ramKills = 0, int bestStreak = 0);

// Special paints, horns, kill effects and accessories: looks and sounds only. One or two for each level, a few for challenges
constexpr int kDriverLevelMax = 40;
enum class PerkKind : int { Paint = 0, Horn, KillFx, Accessory };
constexpr int PerkCount(PerkKind k) { return k == PerkKind::Paint ? kPaintCount : (k == PerkKind::Horn ? kHornCount : (k == PerkKind::KillFx ? kKillFxCount : kAccessoryCount)); }
constexpr uint64_t kPerksBefore311 = (uint64_t{ 1 } << 21) - 1; // Lines of the table that a profile from 3.10 already knows

uint64_t    GetUnlockedPerks(const PlayerProfile& prof);
inline uint64_t GetNewPerks(const PlayerProfile& prof) { return GetUnlockedPerks(prof) & ~prof.seenPerks; }
bool        IsPerkNew(PerkKind kind, int id, const PlayerProfile& prof);
int         GetPerkLevel(int line);                                     // 0 = challenge
int         GetPerkLevel(PerkKind kind, int id);
int         GetPerkTableSize();
std::string GetPerkTableName(int line);                                 // "PEINTURE CARBONE"
const char* GetPerkName(PerkKind kind, int id);                         // id 0 = the free one
bool        IsPerkUnlocked(PerkKind kind, int id, const PlayerProfile& prof);
std::string GetPerkRule(PerkKind kind, int id, const PlayerProfile& prof); // "Niveau 7 (vous : 3)"
// Puts back the free one wherever a locked one is chosen. True if something changed
bool        DropLockedPerks(Settings& s, const PlayerProfile& prof);

} // namespace game
