#include "profile.h"
#include "config.h"

#include <algorithm>

namespace game {

int GetXpForLevel(int level) {
    if (level <= 1) return 0;
    int n = level - 1;
    return n * 350 + n * n * 85;
}

int GetDriverLevel(int xp) {
    int lvl = 1;
    while (lvl < 50 && xp >= GetXpForLevel(lvl + 1)) {
        lvl++;
    }
    return lvl;
}

const char* GetDriverRankTitle(int level) {
    if (level >= 20) return "LEGENDE APEX";
    if (level >= 14) return "GRAND MAITRE";
    if (level >= 9)  return "ELITE";
    if (level >= 6)  return "MERCENAIRE";
    if (level >= 3)  return "CHALLENGER";
    return "ROOKIE";
}

int ApplyDeathmatchToProfile(PlayerProfile& prof, int rank, int kills, int assists,
                             int buildings, int awardsWon) {
    const int prevLevel = GetDriverLevel(prof.xp);
    int xp = 45 + std::max(0, kills) * 12 + std::max(0, assists) * 4 + std::max(0, buildings) * 6
           + std::max(0, awardsWon) * kDM.awardXpBonus;
    if (rank == 1) xp += 110;
    if (rank <= 3) xp += 45;
    prof.xp += xp;
    prof.matches++;
    prof.kills += std::max(0, kills);
    if (rank == 1) prof.wins++;
    prof.lastXpEarned = xp;
    prof.lastLevelUp  = (GetDriverLevel(prof.xp) > prevLevel);
    return xp;
}

} // namespace game
