#pragma once

namespace game {

// Local pilot profile: experience, level and career totals
struct PlayerProfile {
    int  xp      = 0;
    int  matches = 0;
    int  wins    = 0;
    int  kills   = 0;

    // Summary of the last match (not saved)
    int  lastXpEarned = 0;
    bool lastLevelUp  = false;
};

int         GetXpForLevel(int level);
int         GetDriverLevel(int xp);
const char* GetDriverRankTitle(int level);

// Adds the experience of a finished match and returns the amount earned
int ApplyDeathmatchToProfile(PlayerProfile& prof, int rank, int kills, int assists,
                             int buildings, int awardsWon);

} // namespace game
