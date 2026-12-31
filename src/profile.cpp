#include "profile.h"
#include "config.h"

#include <algorithm>

namespace game {

// Steeper and steeper up to level 16, then the same step each time: one level for a few good matches
int GetXpForLevel(int level) {
    constexpr int kSteady = 16, kStep = 3000;
    if (level <= 1) return 0;
    const int n = std::min(level, kSteady) - 1;
    return n * 350 + n * n * 85 + std::max(0, level - kSteady) * kStep;
}

int GetDriverLevel(int xp) {
    int lvl = 1;
    while (lvl < kDriverLevelMax && xp >= GetXpForLevel(lvl + 1)) {
        lvl++;
    }
    return lvl;
}

const char* GetDriverRankTitle(int level) {
    if (level >= 40) return "DIEU DU BITUME";
    if (level >= 30) return "TERREUR DES RONDS-POINTS";
    if (level >= 20) return "LEGENDE APEX";
    if (level >= 14) return "GRAND MAITRE";
    if (level >= 9)  return "ELITE";
    if (level >= 6)  return "MERCENAIRE";
    if (level >= 3)  return "CHALLENGER";
    return "ROOKIE";
}

namespace {

struct Perk {
    PerkKind    kind;
    int         id;
    const char* name;
    int         level;                       // 0 = challenge
    int PlayerProfile::* stat = nullptr;
    int         goal = 0;
    const char* rule = "";
};

// The only place to change to tune the unlocks. The ids travel on the network and in config.ini: never renumber them.
// The place of a line is saved too (seenPerks): the new ones go at the end
const Perk kPerks[] = {
    { PerkKind::Horn,   1, "CAMION",           2 },
    { PerkKind::KillFx, 1, "CONFETTIS",        3 },
    { PerkKind::Paint,  1, "CARBONE",          4 },
    { PerkKind::Horn,   2, "AH-OU-GA",         5 },
    { PerkKind::KillFx, 2, "FLAMMES VERTES",   6 },
    { PerkKind::Paint,  2, "CAMELEON",         7 },
    { PerkKind::Horn,   3, "SIRENE",           8 },
    { PerkKind::KillFx, 3, "ECLAIRS",          9 },
    { PerkKind::Paint,  3, "NEON",            10 },
    { PerkKind::Horn,   4, "CUCARACHA",       11 },
    { PerkKind::KillFx, 4, "FEU D'ARTIFICE",  12 },
    { PerkKind::Paint,  4, "CHROME",          13 },
    { PerkKind::Horn,   5, "8-BIT",           14 },
    { PerkKind::KillFx, 5, "PLUIE D'OR",      15 },
    { PerkKind::Paint,  5, "OR",              16 },
    { PerkKind::Paint,  6, "LAVE",             0, &PlayerProfile::buildings,    25, "Faire tomber 25 immeubles" },
    { PerkKind::Paint,  7, "GALAXIE",          0, &PlayerProfile::wins,          5, "Gagner 5 parties" },
    { PerkKind::Horn,   6, "CANARD",           0, &PlayerProfile::rocketKills,  10, "10 kills a la roquette" },
    { PerkKind::Horn,   7, "TRAIN",            0, &PlayerProfile::ramKills,     10, "10 kills en percutant" },
    { PerkKind::KillFx, 6, "FANTOME",          0, &PlayerProfile::missileKills, 10, "10 kills au missile guide" },
    { PerkKind::KillFx, 7, "SUPERNOVA",        0, &PlayerProfile::bestStreak,    5, "5 kills d'affilee sans mourir" },
    { PerkKind::Accessory, 1, "CANARD GONFLABLE",      3 },
    { PerkKind::Paint,     8, "DRAPEAU",               5 },
    { PerkKind::Accessory, 2, "CORNE DE LICORNE",      7 },
    { PerkKind::Horn,      8, "HYMNE NATIONAL",        9 },
    { PerkKind::Accessory, 3, "MOUSTACHE GEANTE",     11 },
    { PerkKind::Accessory, 4, "CASSEROLES DE MARIAGE", 13 },
    { PerkKind::Accessory, 5, "CLE DE JOUET MECANIQUE", 17 },
    { PerkKind::Horn,      9, "CHEVRE",               18 },
    { PerkKind::KillFx,    8, "BULLES DE SAVON",      19 },
    { PerkKind::Paint,     9, "DISCO BALL",           20 },
    { PerkKind::Accessory, 6, "CUVETTE DE TOILETTES", 21 },
    { PerkKind::Horn,     10, "COUSSIN PETEUR",       22 },
    { PerkKind::Paint,    10, "VACHE",                23 },
    { PerkKind::KillFx,    9, "POP-CORN",             24 },
    { PerkKind::Accessory, 7, "BOUEE FLAMANT ROSE",   25 },
    { PerkKind::Horn,     11, "ACCORDEON",            26 },
    { PerkKind::Paint,    11, "PASTEQUE",             27 },
    { PerkKind::Accessory, 8, "NAIN DE JARDIN",       28 },
    { PerkKind::KillFx,   10, "PLUIE DE CANARDS",     29 },
    { PerkKind::Accessory, 9, "AILERON DE REQUIN",    30 },
    { PerkKind::Horn,     12, "RIRE DE MECHANT",      31 },
    { PerkKind::Paint,    12, "FROMAGE A TROUS",      32 },
    { PerkKind::Accessory, 10, "OREILLES DE LAPIN",   33 },
    { PerkKind::KillFx,   11, "PISTE DE DANSE",       34 },
    { PerkKind::Accessory, 11, "GRILLE-PAIN",         35 },
    { PerkKind::Horn,     13, "KAZOO",                36 },
    { PerkKind::Paint,    13, "ZEBRE",                37 },
    { PerkKind::Accessory, 12, "HELICE",              38 },
    { PerkKind::KillFx,   12, "ARC-EN-CIEL",          39 },
    { PerkKind::Accessory, 13, "COURONNE GEANTE",     40 }
};
constexpr int kPerkLines = static_cast<int>(sizeof(kPerks) / sizeof(kPerks[0]));
static_assert(kPerkLines == kPaintCount + kHornCount + kKillFxCount + kAccessoryCount - 4 && kPerkLines <= 64, "One line for each paint, horn, kill effect and accessory");

const Perk* FindPerk(PerkKind kind, int id) {
    for (const Perk& p : kPerks) if (p.kind == kind && p.id == id) return &p;
    return nullptr;
}
bool Reached(const Perk& p, const PlayerProfile& prof) {
    return p.stat ? prof.*p.stat >= p.goal : GetDriverLevel(prof.xp) >= p.level;
}

} // namespace

uint64_t GetUnlockedPerks(const PlayerProfile& prof) {
    uint64_t m = 0;
    for (int i = 0; i < kPerkLines; ++i) if (Reached(kPerks[i], prof)) m |= uint64_t{ 1 } << i;
    return m;
}

bool IsPerkNew(PerkKind kind, int id, const PlayerProfile& prof) {
    const Perk* p = FindPerk(kind, id);
    return p && ((GetNewPerks(prof) >> (p - kPerks)) & 1u) != 0;
}

int GetPerkLevel(PerkKind kind, int id) { const Perk* p = FindPerk(kind, id); return p ? p->level : 0; }
int GetPerkLevel(int line) { return kPerks[std::clamp(line, 0, kPerkLines - 1)].level; }

int GetPerkTableSize() { return kPerkLines; }

std::string GetPerkTableName(int line) {
    static const char* kKinds[4] = { "PEINTURE ", "KLAXON ", "EFFET ", "" };
    const Perk& p = kPerks[std::clamp(line, 0, kPerkLines - 1)];
    return std::string(kKinds[static_cast<int>(p.kind)]) + p.name;
}

const char* GetPerkName(PerkKind kind, int id) {
    const Perk* p = FindPerk(kind, id);
    return p ? p->name : (kind == PerkKind::Accessory ? "AUCUN" : "CLASSIQUE");
}

bool IsPerkUnlocked(PerkKind kind, int id, const PlayerProfile& prof) {
    const Perk* p = FindPerk(kind, id);
    return !p || Reached(*p, prof);
}

std::string GetPerkRule(PerkKind kind, int id, const PlayerProfile& prof) {
    const Perk* p = FindPerk(kind, id);
    if (!p) return "Toujours disponible";
    if (!p->stat) return "Niveau de pilote " + std::to_string(p->level) + " (vous : niveau " + std::to_string(GetDriverLevel(prof.xp)) + ")";
    return std::string(p->rule) + " (" + std::to_string(std::min(p->goal, prof.*(p->stat))) + " / " + std::to_string(p->goal) + ")";
}

bool DropLockedPerks(Settings& s, const PlayerProfile& prof) {
    bool changed = false;
    auto check = [&](PerkKind kind, int& id) { if (!IsPerkUnlocked(kind, id, prof)) { id = 0; changed = true; } };
    for (CarSetup& c : s.garage) { check(PerkKind::Paint, c.paint); check(PerkKind::Horn, c.horn); check(PerkKind::KillFx, c.killFx); check(PerkKind::Accessory, c.accessory); }
    return changed;
}

int ApplyDeathmatchToProfile(PlayerProfile& prof, int rank, int kills, int assists,
                             int buildings, int awardsWon, int rocketKills, int missileKills,
                             int ramKills, int bestStreak) {
    const uint64_t before = GetUnlockedPerks(prof);
    const int prevLevel = GetDriverLevel(prof.xp);
    int xp = 45 + std::max(0, kills) * 12 + std::max(0, assists) * 4 + std::max(0, buildings) * 6
           + std::max(0, awardsWon) * kDM.awardXpBonus;
    if (rank == 1) xp += 110;
    if (rank <= 3) xp += 45;
    prof.xp += xp;
    prof.matches++;
    prof.kills += std::max(0, kills);
    if (rank == 1) prof.wins++;
    prof.buildings    += std::max(0, buildings);
    prof.rocketKills  += std::max(0, rocketKills);
    prof.missileKills += std::max(0, missileKills);
    prof.ramKills     += std::max(0, ramKills);
    prof.bestStreak    = std::max(prof.bestStreak, bestStreak);
    prof.lastUnlocks   = GetUnlockedPerks(prof) & ~before;
    prof.lastXpEarned = xp;
    prof.lastLevelUp  = (GetDriverLevel(prof.xp) > prevLevel);
    return xp;
}

} // namespace game
