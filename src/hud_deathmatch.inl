// Deathmatch Cyberpunk: configuration screen, combat HUD & results.
// Included at the end of hud.cpp so it shares the UI palette and drawing helpers.

namespace game {

namespace {

constexpr Color kDmPink   = { 255,  54, 156, 255 };
constexpr Color kDmCyan   = {  52, 232, 255, 255 };
constexpr Color kDmOrange = { 255, 132,  36, 255 };
constexpr Color kDmGold   = { 255, 204,  44, 255 };
constexpr Color kHudPlate = {   8,  11,  22, 158 }; // Behind the figures of the combat screen: the city stays visible

inline Color DmHpColor(float f) {
    return (f > 0.55f) ? kUi.success : (f > 0.28f ? kUi.warning : kUi.danger);
}

const char* DmWeaponShort(DmWeaponKind w) {
    switch (w) {
        case DmWeaponKind::Rockets:        return "ROQUETTES";
        case DmWeaponKind::HomingMissiles: return "MISSILES";
        case DmWeaponKind::Mines:          return "MINES";
        case DmWeaponKind::Emp:            return "EMP";
        case DmWeaponKind::NitroRam:       return "BELIER NITRO";
        case DmWeaponKind::SuperOrbital:   return "MORTIER ORBITAL";
        case DmWeaponKind::Switch:         return "SWITCH";
        case DmWeaponKind::OrbitalStrike:  return "FRAPPE ORBITALE";
        case DmWeaponKind::HotPotato:      return "PATATE CHAUDE";
        case DmWeaponKind::BlackHole:      return "TROU NOIR";
        case DmWeaponKind::Ghost:          return "FANTOME";
        default:                           return "AUCUNE";
    }
}

Color DmWeaponColor(DmWeaponKind w) { return w == DmWeaponKind::None ? kUi.textMuted : DmWeaponTint(w); }

const char* DmWeaponHint(DmWeaponKind w) {
    switch (w) {
        case DmWeaponKind::Rockets:        return "tir tout droit";
        case DmWeaponKind::HomingMissiles: return "garde la cible en vue";
        case DmWeaponKind::Mines:          return "se pose derriere toi";
        case DmWeaponKind::Emp:            return "paralyse autour de toi";
        case DmWeaponKind::NitroRam:       return "fonce dans une voiture";
        case DmWeaponKind::SuperOrbital:   return "6 obus chercheurs";
        case DmWeaponKind::Switch:         return "echange ta place";
        case DmWeaponKind::OrbitalStrike:  return "le feu sur la ville";
        case DmWeaponKind::HotPotato:      return "bombe sur un rival";
        case DmWeaponKind::BlackHole:      return "aspire puis explose";
        case DmWeaponKind::Ghost:          return "invisible sans tirer";
        default:                           return "";
    }
}

// Small drawn icons, readable without looking straight at them
void DrawPickupIcon(Vector2 c, float r, DmWeaponKind w, Color col) {
    auto tri = [&](Vector2 a, Vector2 b, Vector2 d) { DrawTriangle(a, b, d, col); DrawTriangle(a, d, b, col); };
    auto at  = [&](float x, float y) { return Vector2{ c.x + x * r, c.y + y * r }; };
    auto rocket = [&](float dx, float s) {
        DrawRectangleV(at(dx - 0.16f * s, -0.45f * s), { 0.32f * s * r, 1.0f * s * r }, col);
        tri(at(dx, -1.0f * s), at(dx - 0.16f * s, -0.45f * s), at(dx + 0.16f * s, -0.45f * s));
        tri(at(dx - 0.42f * s, 0.75f * s), at(dx + 0.42f * s, 0.75f * s), at(dx, 0.05f * s));
    };
    switch (w) {
        case DmWeaponKind::Rockets:        rocket(-0.45f, 0.85f); rocket(0.45f, 0.85f); break;
        case DmWeaponKind::HomingMissiles: rocket(0.0f, 0.72f); DrawRing(c, r * 0.90f, r * 1.06f, 0.0f, 360.0f, 28, col); break;
        case DmWeaponKind::Mines:
            DrawCircleV(c, r * 0.62f, col);
            for (int k = 0; k < 8; ++k) { const float a = static_cast<float>(k) * PI / 4.0f; DrawLineEx(c, at(std::cos(a), std::sin(a)), std::max(2.0f, r * 0.17f), col); }
            break;
        case DmWeaponKind::Emp:
            tri(at(0.25f, -1.0f), at(-0.55f, 0.15f), at(0.10f, 0.15f));
            tri(at(-0.25f, 1.0f), at(0.55f, -0.15f), at(-0.10f, -0.15f));
            break;
        case DmWeaponKind::NitroRam:
            for (int k = 0; k < 3; ++k) { const float x = -0.75f + 0.55f * static_cast<float>(k); DrawLineEx(at(x, -0.7f), at(x + 0.5f, 0.0f), r * 0.24f, col); DrawLineEx(at(x + 0.5f, 0.0f), at(x, 0.7f), r * 0.24f, col); }
            break;
        case DmWeaponKind::Switch: // Two opposite arrows
            for (float s : { -1.0f, 1.0f }) {
                DrawLineEx(at(-0.85f * s, 0.38f * s), at(0.35f * s, 0.38f * s), r * 0.26f, col);
                tri(at(0.95f * s, 0.38f * s), at(0.25f * s, 0.80f * s), at(0.25f * s, -0.04f * s));
            }
            break;
        case DmWeaponKind::OrbitalStrike: // Beam falling into a circle
            DrawRing(at(0.0f, 0.45f), r * 0.42f, r * 0.60f, 0.0f, 360.0f, 28, col);
            DrawLineEx(at(0.0f, -1.0f), at(0.0f, 0.30f), r * 0.24f, col);
            tri(at(-0.32f, 0.10f), at(0.32f, 0.10f), at(0.0f, 0.58f));
            break;
        case DmWeaponKind::HotPotato: // Round bomb and its fuse
            DrawCircleV(at(-0.10f, 0.22f), r * 0.66f, col);
            DrawLineEx(at(0.28f, -0.25f), at(0.55f, -0.62f), r * 0.18f, col);
            for (int k = 0; k < 5; ++k) { const float a = -0.9f + 0.7f * static_cast<float>(k) - 0.6f; DrawLineEx(at(0.62f, -0.70f), at(0.62f + 0.34f * std::cos(a), -0.70f + 0.34f * std::sin(a)), std::max(1.5f, r * 0.09f), col); }
            break;
        case DmWeaponKind::BlackHole: // Spiral
            for (int arm = 0; arm < 3; ++arm) for (int k = 0; k < 9; ++k) {
                auto on = [&](int i) { const float t = static_cast<float>(i) / 9.0f, a = static_cast<float>(arm) * 2.0f * PI / 3.0f + 2.6f * t; return at(std::cos(a) * (0.30f + 0.70f * t), std::sin(a) * (0.30f + 0.70f * t)); };
                DrawLineEx(on(k), on(k + 1), r * (0.26f - 0.02f * static_cast<float>(k)), col);
            }
            break;
        case DmWeaponKind::Ghost:
            DrawCircleV(at(0.0f, -0.22f), r * 0.66f, col);
            DrawRectangleV(at(-0.66f, -0.22f), { 1.32f * r, 0.80f * r }, col);
            for (int k = 0; k < 3; ++k) { const float x = -0.66f + 0.44f * static_cast<float>(k); tri(at(x, 0.56f), at(x + 0.44f, 0.56f), at(x + 0.22f, 0.95f)); }
            for (float x : { -0.26f, 0.26f }) DrawCircleV(at(x, -0.24f), r * 0.15f, Color{ 10, 14, 26, 255 });
            break;
        case DmWeaponKind::SuperOrbital: // Six shells over the roofs, falling on their mark
            for (int k = 0; k < 6; ++k) { const float a = PI * (1.0f - static_cast<float>(k) / 6.0f); DrawCircleV(at(0.05f + 0.72f * std::cos(a), 0.20f - 0.95f * std::sin(a)), r * (0.11f + 0.022f * static_cast<float>(k)), col); }
            DrawRing(at(0.62f, 0.62f), r * 0.24f, r * 0.38f, 0.0f, 360.0f, 24, col);
            tri(at(-1.0f, 0.95f), at(-0.45f, 0.95f), at(-0.62f, 0.38f));
            break;
        default:
            DrawRectangleV(at(-0.24f, -0.85f), { 0.48f * r, 1.70f * r }, col);
            DrawRectangleV(at(-0.85f, -0.24f), { 1.70f * r, 0.48f * r }, col);
            break;
    }
}

int CyclePreset(int cur, const int* values, int count, int delta) {
    int idx = 0;
    for (int i = 0; i < count; ++i) if (values[i] == cur) idx = i;
    return values[(idx + delta + count) % count];
}

constexpr int kDmTimePresets[3] = { 180, 300, 480 };
constexpr int kDmKillPresets[3] = { 10, 15, 25 };
constexpr int kDmBotPresets[4]  = { 6, 8, 10, 12 };

void DmFormatText(DmWinFormat f, int timeSec, int kills, char* buf, size_t n) {
    if (f == DmWinFormat::TimeOnly)       std::snprintf(buf, n, "%d MIN", timeSec / 60);
    else if (f == DmWinFormat::KillsOnly) std::snprintf(buf, n, "PREMIER A %d KILLS", kills);
    else                                  std::snprintf(buf, n, "%d MIN  |  %d KILLS", timeSec / 60, kills);
}

// ------------------------------------------------------------ Config screen
enum DmMenuRow : int {
    DmRowVehicle = 0,
    DmRowFormat,
    DmRowTime,
    DmRowKills,
    DmRowBots,
    DmRowCity,

    DmRowAmbiance,
    DmRowDifficulty,
    DmRowFuncDmg,
    DmRowStart,
    DmRowBack,
    DmRowCount
};

struct DmMenuLayout {
    UiMetrics m;
    float bx, by, bw, bh, leftW, listY, step, rowH;
};

DmMenuLayout ComputeDmMenuLayout() {
    DmMenuLayout L{};
    L.m = ComputeUiMetrics();
    const float sc = L.m.scale;
    L.bw = std::min(std::round(1000.0f * sc), L.m.sw - 36.0f);
    L.bh = std::min(std::round(600.0f * sc),  L.m.sh - 36.0f);
    L.bx = (L.m.sw - L.bw) * 0.5f;
    L.by = (L.m.sh - L.bh) * 0.5f;
    L.leftW = std::round(L.bw * 0.54f);
    L.listY = L.by + std::round(88.0f * sc);
    const float footer = std::round(30.0f * sc);
    L.step  = std::max(24.0f, (L.by + L.bh - footer - L.listY) / static_cast<float>(DmRowCount));
    L.rowH  = L.step - 5.0f;
    return L;
}

// Picture of the car on the right: click on it to open the Garage
Rectangle DmMenuCarRect(const DmMenuLayout& L) {
    const float rw = L.bw - L.leftW - 26.0f, bottom = L.by + L.bh - std::round(30.0f * L.m.scale);
    return Rectangle{ L.bx + L.leftW + 6.0f, L.listY, rw, std::min(std::round((bottom - L.listY) * 0.45f), rw * 0.55f) };
}

// ------------------------------------------------------------ Garage
enum GarageRow : int {
    GarVehicle = 0,
    GarBody,
    GarStyle,
    GarPaint,
    GarCountry,
    GarAccessory,
    GarHorn,
    GarKillFx,
    GarSpikes,
    GarCopy,
    GarBack,
    GarCount
};

struct GarageLayout {
    UiMetrics m;
    float bx, by, bw, bh, leftW, listY, step, rowH, footY;
    Rectangle tab[kDmArchetypeCount], car, next;
};

GarageLayout ComputeGarageLayout() {
    GarageLayout L{};
    L.m = ComputeUiMetrics();
    const float sc = L.m.scale;
    L.bw = std::min(std::round(1160.0f * sc), L.m.sw - 36.0f);
    L.bh = std::min(std::round(640.0f * sc),  L.m.sh - 36.0f);
    L.bx = (L.m.sw - L.bw) * 0.5f;
    L.by = (L.m.sh - L.bh) * 0.5f;
    L.leftW = std::round(L.bw * 0.44f);
    const float tabY = L.by + std::round(62.0f * sc), tabH = std::round(38.0f * sc), tabW = (L.bw - 40.0f - 16.0f) / 3.0f;
    for (int i = 0; i < kDmArchetypeCount; ++i) L.tab[i] = Rectangle{ L.bx + 20.0f + static_cast<float>(i) * (tabW + 8.0f), tabY, tabW, tabH };
    L.listY = tabY + tabH + std::round(12.0f * sc);
    L.footY = L.by + L.bh - std::round(24.0f * sc);
    const float nextH = std::round(112.0f * sc), listH = L.footY - 6.0f - L.listY;
    L.step = std::max(22.0f, listH / static_cast<float>(GarCount - 1));
    L.rowH = L.step - 5.0f;
    const float rx = L.bx + L.leftW + 6.0f, rw = L.bw - L.leftW - 26.0f;
    L.next = Rectangle{ rx, L.footY - 6.0f - nextH, rw, nextH };
    L.car  = Rectangle{ rx, L.listY, rw, L.next.y - 8.0f - L.listY };
    return L;
}

Rectangle GarageRowRect(const GarageLayout& L, int row) { // The first line is the row of tabs
    if (row == GarVehicle) return Rectangle{ L.tab[0].x, L.tab[0].y, L.bw - 40.0f, L.tab[0].height };
    return Rectangle{ L.bx + 20.0f, L.listY + static_cast<float>(row - 1) * L.step, L.leftW - 28.0f, L.rowH };
}

Rectangle GarageArrowRect(const GarageLayout& L, int row, bool rightSide) {
    const Rectangle rr = GarageRowRect(L, row);
    const float h = std::clamp(rr.height - 8.0f, 15.0f, 24.0f), w = std::round(24.0f * L.m.scale), xr = rr.x + rr.width - w - 6.0f;
    return Rectangle{ rightSide ? xr : xr - w - 5.0f, rr.y + (rr.height - h) * 0.5f, w, h };
}

// Lines whose choices are unlocked while playing
int* GaragePerk(CarSetup& c, int row, PerkKind& kind) {
    switch (row) {
        case GarPaint:     kind = PerkKind::Paint;     return &c.paint;
        case GarHorn:      kind = PerkKind::Horn;      return &c.horn;
        case GarKillFx:    kind = PerkKind::KillFx;    return &c.killFx;
        case GarAccessory: kind = PerkKind::Accessory; return &c.accessory;
        default:           return nullptr;
    }
}

Rectangle DmMenuRowRect(const DmMenuLayout& L, int row) {
    return Rectangle{ L.bx + 20.0f, L.listY + static_cast<float>(row) * L.step, L.leftW - 28.0f, L.rowH };
}

Rectangle DmMenuArrowRect(const DmMenuLayout& L, int row, bool rightSide) {
    Rectangle rr = DmMenuRowRect(L, row);
    float h  = std::clamp(rr.height - 8.0f, 15.0f, 24.0f);
    float w  = std::round(24.0f * L.m.scale);
    float xr = rr.x + rr.width - w - 6.0f;
    return Rectangle{ rightSide ? xr : xr - w - 5.0f, rr.y + (rr.height - h) * 0.5f, w, h };
}

bool DmRowEnabled(int row, DmWinFormat f) {
    if (row == DmRowTime)  return f != DmWinFormat::KillsOnly;
    if (row == DmRowKills) return f != DmWinFormat::TimeOnly;
    return true;
}

// Streets, water, buildings and ring road, common to the menu plan and to the radar
template <typename ToMap>
void DrawCityMap(const CityArena& arena, float k, float reach, Vector3 around, Rectangle clip, ToMap toMap) {
    auto near = [&](Vector3 p, float pad) { return std::fabs(p.x - around.x) + std::fabs(p.z - around.z) < reach + pad; };
    auto quad = [&](const Vector2 (&q)[4], Color c) {
        const auto [x0, x1] = std::minmax({ q[0].x, q[1].x, q[2].x, q[3].x });
        const auto [y0, y1] = std::minmax({ q[0].y, q[1].y, q[2].y, q[3].y });
        if (x1 < clip.x || x0 > clip.x + clip.width || y1 < clip.y || y0 > clip.y + clip.height) return;
        const bool turned = (q[1].x - q[0].x) * (q[2].y - q[0].y) - (q[1].y - q[0].y) * (q[2].x - q[0].x) > 0.0f; // Only one side of a triangle shows
        if (turned) { DrawTriangle(q[0], q[2], q[1], c); DrawTriangle(q[0], q[3], q[2], c); }
        else        { DrawTriangle(q[0], q[1], q[2], c); DrawTriangle(q[0], q[2], q[3], c); }
    };
    auto stroke = [&](Vector3 a, Vector3 b, float th, Color c) {
        const Vector2 p = toMap(a.x, a.z), q = toMap(b.x, b.z);
        if (std::max(p.x, q.x) < clip.x - th || std::min(p.x, q.x) > clip.x + clip.width + th || std::max(p.y, q.y) < clip.y - th || std::min(p.y, q.y) > clip.y + clip.height + th) return;
        DrawLineEx(p, q, th, c);
    };
    for (int bx = 0; bx < 9; ++bx) for (int bz = 0; bz < 9; ++bz) { // Parks and building sites
        const District d = arena.DistrictOf(bx, bz);
        if (d != District::Park && d != District::Site) continue;
        const float u = CityArena::BlockCenterCoord(bx), v = CityArena::BlockCenterCoord(bz);
        if (!near(arena.ToWorld(u, v), 90.0f)) continue;
        Vector2 q[4];
        for (int i = 0; i < 4; ++i) { const Vector3 w = arena.ToWorld(u + ((i == 1 || i == 2) ? 46.0f : -46.0f), v + (i >= 2 ? 46.0f : -46.0f)); q[i] = toMap(w.x, w.z); }
        quad(q, d == District::Park ? Color{ 34, 84, 48, 200 } : Color{ 96, 74, 44, 170 });
    }
    const auto& nodes = arena.GetNavNodes();
    for (const auto& n : nodes) {
        if (!near(n.pos, 60.0f)) continue;
        for (int nb : n.neighbors) {
            const auto& o = nodes[static_cast<size_t>(nb)];
            if (nb < n.id || n.isPlaza || o.isPlaza) continue;
            const bool ramp = n.isRamp || o.isRamp, under = n.level < 0 || o.level < 0;
            if (n.level == 1 && o.level == 1 && !ramp) continue; // Drawn below
            const Color c = under ? Color{ kDmCyan.r, kDmCyan.g, kDmCyan.b, 70 } : (ramp ? Color{ kDmGold.r, kDmGold.g, kDmGold.b, 170 } : Color{ 30, 40, 62, 255 });
            stroke(n.pos, o.pos, std::max(1.5f, (ramp || under ? 11.0f : 21.0f) * k), c);
        }
    }
    for (const auto& line : arena.GetCanalLines()) {
        for (size_t i = 1; i < line.size(); ++i) {
            if (near(line[i], 30.0f)) stroke(line[i - 1], line[i], std::max(2.0f, 16.0f * k), Color{ 24, 104, 150, 255 });
        }
    }
    for (const auto& b : arena.GetBuildings()) {
        if (!near(b.center, 40.0f)) continue;
        Vector2 q[4];
        for (int i = 0; i < 4; ++i) {
            const Vector3 w = b.PointToWorld((i == 1 || i == 2) ? b.halfW : -b.halfW, 0.0f, (i >= 2) ? b.halfD : -b.halfD);
            q[i] = toMap(w.x, w.z);
        }
        Color c = b.style == CityStyle::Containers ? Color{ 128, 78, 44, 235 } : Color{ 58, 78, 118, 235 };
        if (b.style != CityStyle::Containers) switch (b.district) { // A tint for each kind of district
            case District::Business:   c = Color{ 66, 104, 168, 235 };  break;
            case District::OldTown:    c = Color{ 126, 74, 70, 235 };   break;
            case District::Industrial: c = Color{ 104, 108, 108, 235 }; break;
            case District::Site:       c = Color{ 168, 132, 62, 235 };  break;
            default: break;
        }
        quad(q, (b.state != CityBuildingState::Intact) ? Color{ 92, 58, 40, 150 } : c);
    }
    for (const auto& b : arena.GetBuildings()) { // Where a building is about to land
        const float w = b.FallWarning();
        if (w <= 0.0f || !near(b.center, 60.0f + b.height)) continue;
        float len = 0.0f, half = 0.0f;
        b.FallRect(len, half);
        Vector2 q[4];
        for (int i = 0; i < 4; ++i) {
            const float al = (i == 1 || i == 2) ? len : 0.0f, si = (i >= 2) ? half : -half;
            q[i] = toMap(b.center.x + b.fallDir.x * al - b.fallDir.y * si, b.center.z + b.fallDir.y * al + b.fallDir.x * si);
        }
        const float beat = 0.5f + 0.5f * std::sin(static_cast<float>(GetTime()) * (6.0f + 9.0f * w));
        quad(q, Color{ 255, 46, 24, static_cast<unsigned char>(110.0f + 110.0f * beat) });
        for (int i = 0; i < 4; ++i) DrawLineEx(q[i], q[(i + 1) % 4], 2.0f, Color{ 255, 150, 60, 255 });
    }
    auto loop = [&](const std::vector<Vector3>& pts, float th, Color c) {
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vector3 &a = pts[i], &b = pts[(i + 1) % pts.size()];
            if (near(a, 40.0f)) stroke(a, b, th, c);
        }
    };
    loop(arena.GetRingLine(), std::max(2.0f, kDM.ringRoadHalfWidth * 2.0f * k), Color{ kDmGold.r, kDmGold.g, kDmGold.b, 130 });
    loop(arena.GetLimitLine(), 2.0f, kUi.danger);
}

// Real plan of the city chosen in the menus
void DrawCityPlan(Rectangle box, DmCity city, uint32_t seed) {
    // Computed aside: the menu never waits for it, the previous plan stays until then
    static CityArena plan;
    static std::future<CityArena> coming;
    static bool ready = false;
    if (coming.valid() && coming.wait_for(std::chrono::seconds(0)) == std::future_status::ready) { plan = coming.get(); ready = true; }
    if (!coming.valid() && (!ready || plan.GetSeed() != seed || plan.GetCity() != city))
        coming = std::async(std::launch::async, [seed, city] { CityArena a; a.BuildCPUOnly(seed, city); return a; });
    DrawRectangleRounded(box, 0.06f, 5, Color{ 7, 10, 20, 235 });
    DrawRectangleRoundedLinesEx(box, 0.06f, 5, 1.2f, Color{ kDmPink.r, kDmPink.g, kDmPink.b, 130 });
    if (!ready) return;
    float x0 = 0.0f, x1 = 0.0f, z0 = 0.0f, z1 = 0.0f;
    for (const Vector3& p : plan.GetLimitLine()) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); z0 = std::min(z0, p.z); z1 = std::max(z1, p.z); }
    const float k = (std::min(box.width, box.height) - 14.0f) / std::max(x1 - x0, z1 - z0);
    const float cx = box.x + box.width * 0.5f, cy = box.y + box.height * 0.5f, mx = 0.5f * (x0 + x1), mz = 0.5f * (z0 + z1);
    auto toMap = [&](float x, float z) { return Vector2{ cx + (x - mx) * k, cy + (z - mz) * k }; };
    DrawCityMap(plan, k, 1e6f, { 0, 0, 0 }, { -1e6f, -1e6f, 2e6f, 2e6f }, toMap);
    for (int i = 0; i < 3; ++i) {
        const Vector3 p = plan.GetPlazaCenter(i);
        DrawCircleV(toMap(p.x, p.z), 3.0f, kDmOrange);
    }
}

// Announcement with a soft pop-in
void DrawCenteredCrisp(const char* txt, float cx, float y, int font, Color c, float alpha, int thick) {
    int w = UiMeasureText(txt, font);
    DrawCrispText(txt, static_cast<int>(cx - static_cast<float>(w) * 0.5f), static_cast<int>(y), font,
                  WithAlpha(c, alpha), WithAlpha(BLACK, alpha * 0.85f), thick);
}

bool ProjectToScreen(Vector3 p, const Camera3D& cam, Vector2& out) {
    Vector3 f = Vector3Subtract(cam.target, cam.position);
    if (Vector3DotProduct(Vector3Subtract(p, cam.position), f) <= 0.5f) return false;
    out = GetWorldToScreen(p, cam);
    return std::isfinite(out.x) && std::isfinite(out.y);
}

void DrawBracket(Rectangle r, float len, float thick, Color c) {
    const float x1 = r.x + r.width, y1 = r.y + r.height;
    DrawLineEx({ r.x, r.y }, { r.x + len, r.y }, thick, c); DrawLineEx({ r.x, r.y }, { r.x, r.y + len }, thick, c);
    DrawLineEx({ x1, r.y }, { x1 - len, r.y }, thick, c);   DrawLineEx({ x1, r.y }, { x1, r.y + len }, thick, c);
    DrawLineEx({ r.x, y1 }, { r.x + len, y1 }, thick, c);   DrawLineEx({ r.x, y1 }, { r.x, y1 - len }, thick, c);
    DrawLineEx({ x1, y1 }, { x1 - len, y1 }, thick, c);     DrawLineEx({ x1, y1 }, { x1, y1 - len }, thick, c);
}

struct DmResultsLayout {
    UiMetrics m;
    float bx, by, bw, bh;
    Rectangle btn[3];
};

DmResultsLayout ComputeDmResultsLayout(int buttons) {
    DmResultsLayout R{};
    R.m = ComputeUiMetrics();
    const float sc = R.m.scale;
    R.bw = std::min(std::round(980.0f * sc), R.m.sw - 36.0f);
    R.bh = std::min(std::round(590.0f * sc), R.m.sh - 36.0f);
    R.bx = (R.m.sw - R.bw) * 0.5f;
    R.by = (R.m.sh - R.bh) * 0.5f;
    const float btnH = std::round(40.0f * sc);
    const float gap  = std::round(12.0f * sc);
    const float btnW = (R.bw - 56.0f - gap * static_cast<float>(buttons - 1)) / static_cast<float>(buttons);
    const float btnY = R.by + R.bh - btnH - std::round(16.0f * sc);
    for (int i = 0; i < buttons; ++i) R.btn[i] = Rectangle{ R.bx + 28.0f + (btnW + gap) * static_cast<float>(i), btnY, btnW, btnH };
    return R;
}

std::vector<const DmCar*> DmStandings(const DeathmatchWorld& dm) {
    std::vector<const DmCar*> v;
    v.reserve(dm.GetCars().size());
    for (const auto& c : dm.GetCars()) v.push_back(&c);
    std::sort(v.begin(), v.end(), [](const DmCar* a, const DmCar* b) {
        return a->rank != b->rank ? a->rank < b->rank : a->id < b->id;
    });
    return v;
}

} // namespace

// ============================================================================
// Deathmatch configuration screen
// ============================================================================

MenuAction HudAndMenus::UpdateGarage(const ControlInput& input, Settings& s, bool& outClickSfx) {
    outClickSfx = false;
    if (input.menuBack) { outClickSfx = true; return MenuAction::ReturnToMenu; }
    if (input.menuUp)   { garageIdx_ = (garageIdx_ - 1 + GarCount) % GarCount; outClickSfx = true; }
    if (input.menuDown) { garageIdx_ = (garageIdx_ + 1) % GarCount; outClickSfx = true; }
    int  delta   = input.menuRight ? 1 : (input.menuLeft ? -1 : 0);
    bool confirm = input.menuConfirm;

    const GarageLayout L = ComputeGarageLayout();
    const Vector2 mp = GetMousePosition();
    const bool moved = Vector2LengthSqr(GetMouseDelta()) > 0.25f, click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    for (int i = 0; i < GarCount; ++i) {
        if (!CheckCollisionPointRec(mp, GarageRowRect(L, i))) continue;
        if (moved || click) garageIdx_ = i;
        if (!click) break;
        outClickSfx = true;
        if (i == GarVehicle) {
            for (int k = 0; k < kDmArchetypeCount; ++k) if (CheckCollisionPointRec(mp, L.tab[k])) { s.dmVehicleArchetype = static_cast<DmArchetype>(k); return MenuAction::SettingsChanged; }
            return MenuAction::None;
        }
        if (CheckCollisionPointRec(mp, GarageArrowRect(L, i, false)))     delta = -1;
        else if (CheckCollisionPointRec(mp, GarageArrowRect(L, i, true))) delta = 1;
        else                                                              confirm = true;
        break;
    }

    if (garageIdx_ == GarBack) return confirm ? MenuAction::ReturnToMenu : MenuAction::None;
    CarSetup& c = s.Car();
    if (garageIdx_ == GarCopy) {
        if (!confirm) return MenuAction::None;
        const CarSetup from = c;
        for (CarSetup& g : s.garage) g = from;
        copiedAt_ = static_cast<float>(GetTime());
        outClickSfx = true;
        return MenuAction::SettingsChanged;
    }
    if (garageIdx_ == GarStyle && confirm && delta == 0) { c.look = GetRandomValue(0, 65535); outClickSfx = true; return MenuAction::SettingsChanged; }
    if (confirm && delta == 0) delta = 1;
    if (delta == 0) return MenuAction::None;
    outClickSfx = true;
    PerkKind kind{};
    if (int* id = GaragePerk(c, garageIdx_, kind)) { *id = (*id + delta + PerkCount(kind)) % PerkCount(kind); return MenuAction::SettingsChanged; }
    switch (garageIdx_) {
        case GarVehicle: s.dmVehicleArchetype = static_cast<DmArchetype>((static_cast<int>(s.dmVehicleArchetype) + delta + kDmArchetypeCount) % kDmArchetypeCount); break;
        case GarBody:    c.body    = (c.body + delta + kLookBodyCount) % kLookBodyCount; break;
        case GarStyle:   c.look    = (c.look + delta + 65536) % 65536; break;
        case GarCountry: c.country = (c.country + delta + kCountryCount) % kCountryCount; break;
        case GarSpikes:  c.spikes  = !c.spikes; break;
        default: return MenuAction::None;
    }
    return MenuAction::SettingsChanged;
}

void HudAndMenus::DrawGarage(const Settings& s, const Texture2D* garage, const PlayerProfile& profile) const {
    const GarageLayout L = ComputeGarageLayout();
    const float sc = L.m.scale, fade = overlayFade_;
    const Vector2 mouse = GetMousePosition();
    const int f12 = std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 17);
    CarSetup c = s.Car();

    DrawRectangle(0, 0, static_cast<int>(L.m.sw), static_cast<int>(L.m.sh), WithAlpha(Color{ 5, 6, 16, 110 }, fade));
    DrawGlassCard({ L.bx, L.by, L.bw, L.bh }, 0.04f, Color{ 9, 10, 24, 232 }, Color{ kDmGold.r, kDmGold.g, kDmGold.b, 190 }, kDmGold, true, fade, true);
    DrawCrispText("GARAGE", static_cast<int>(L.bx + 22.0f), static_cast<int>(L.by + std::round(16.0f * sc)), std::clamp(static_cast<int>(std::round(28.0f * sc)), 20, 40), WithAlpha(kDmGold, fade), WithAlpha(BLACK, fade), 2);
    DrawTextRightFitted("Un reglage pour chaque vehicule. Rien ne change au combat, sauf les pointes qui embrochent les pietons.", static_cast<int>(L.bx + L.bw - 22.0f), static_cast<int>(L.by + std::round(26.0f * sc)),
                        static_cast<int>(L.bw * 0.70f), std::clamp(static_cast<int>(std::round(13.0f * sc)), 10, 16), 9, kUi.textSecondary, false, 0, fade);

    for (int i = 0; i < kDmArchetypeCount; ++i) {
        const Rectangle r = L.tab[i];
        const bool on = i == static_cast<int>(s.dmVehicleArchetype), sel = on && garageIdx_ == GarVehicle, hov = CheckCollisionPointRec(mouse, r);
        DrawRectangleRounded(r, 0.22f, 5, WithAlpha(on ? Color{ kDmGold.r, kDmGold.g, kDmGold.b, 84 } : (hov ? kUi.bgRowHover : kUi.bgRow), fade));
        DrawRectangleRoundedLinesEx(r, 0.22f, 5, sel ? 2.0f : 1.0f, WithAlpha(sel ? WHITE : (on ? kDmGold : kUi.borderSubtle), fade));
        const int f = std::clamp(static_cast<int>(r.height * 0.46f), 12, 20);
        DrawCenteredCrisp(DmArchetypeLabel(static_cast<DmArchetype>(i)), r.x + r.width * 0.5f, r.y + (r.height - static_cast<float>(SnapPixelFont(f))) * 0.5f, f, on ? WHITE : kUi.textSecondary, fade, 1);
    }

    static const char* kLabels[GarCount] = { "", "Carrosserie", "Style", "Peinture", "Pays", "Accessoire", "Klaxon", "Effet de kill", "Pare-chocs a pointes", "COPIER SUR LES DEUX AUTRES", "<<  RETOUR" };
    const int rowF = std::clamp(static_cast<int>(L.rowH * 0.46f), 11, 18);
    for (int i = GarBody; i < GarCount; ++i) {
        const Rectangle r = GarageRowRect(L, i);
        const bool sel = i == garageIdx_, hov = CheckCollisionPointRec(mouse, r);
        const float ty = r.y + (r.height - static_cast<float>(SnapPixelFont(rowF))) * 0.5f;
        if (i >= GarCopy) {
            const bool done = i == GarCopy && static_cast<float>(GetTime()) - copiedAt_ < 1.6f;
            const Color ac = done ? kUi.success : (i == GarCopy ? kUi.info : kUi.danger);
            DrawRectangleRounded(r, 0.22f, 5, WithAlpha(Color{ ac.r, ac.g, ac.b, static_cast<unsigned char>(sel || done ? 96 : 28) }, fade));
            DrawRectangleRoundedLinesEx(r, 0.22f, 5, sel ? 1.6f : 1.0f, WithAlpha(sel ? WHITE : ac, fade));
            DrawCenteredCrisp(done ? "COPIE FAITE" : kLabels[i], r.x + r.width * 0.5f, ty, rowF, WHITE, fade, 1);
            continue;
        }
        DrawRectangleRounded(r, 0.22f, 5, WithAlpha(sel ? Color{ kDmGold.r, kDmGold.g, kDmGold.b, 54 } : (hov ? kUi.bgRowHover : kUi.bgRow), fade));
        if (sel) {
            DrawRectangleRoundedLinesEx(r, 0.22f, 5, 1.3f, WithAlpha(kDmGold, fade));
            DrawRectangleRounded({ r.x, r.y + 2.0f, 3.5f, r.height - 4.0f }, 0.5f, 4, WithAlpha(kDmGold, fade));
        }
        DrawTextFitted(kLabels[i], static_cast<int>(r.x + 12.0f), static_cast<int>(ty), static_cast<int>(r.width * 0.36f), rowF, 10, sel ? WHITE : kUi.textSecondary, sel, 1, fade);
        PerkKind kind{};
        const int* id = GaragePerk(c, i, kind);
        const bool locked = id && !IsPerkUnlocked(kind, *id, profile);
        if (id) { // How many of this kind have never been seen
            int fresh = 0;
            for (int k = 1; k < PerkCount(kind); ++k) fresh += IsPerkNew(kind, k, profile) ? 1 : 0;
            if (fresh > 0) {
                char n[24]; std::snprintf(n, sizeof(n), "+%d", fresh);
                const float bw = std::round(30.0f * sc), bh = std::round(16.0f * sc);
                DrawPillBadge({ r.x + 12.0f + static_cast<float>(UiMeasureText(kLabels[i], FitFontSize(kLabels[i], static_cast<int>(r.width * 0.36f), rowF, 10))) + 8.0f, r.y + (r.height - bh) * 0.5f, bw, bh }, n, 10, Color{ 150, 104, 16, 240 }, kDmGold, WHITE, fade);
            }
        }
        char v[64];
        switch (i) {
            case GarBody:    std::snprintf(v, sizeof(v), "%s", CarBodyName(s.dmVehicleArchetype, c.body)); break;
            case GarStyle:   std::snprintf(v, sizeof(v), "N. %05d", c.look); break;
            case GarCountry: std::snprintf(v, sizeof(v), "%s", CountryName(c.country)); break;
            case GarSpikes:  std::snprintf(v, sizeof(v), "%s", c.spikes ? "MONTE" : "SANS"); break;
            default: {
                const char* name = id ? GetPerkName(kind, *id) : "";
                const int   need = locked ? GetPerkLevel(kind, *id) : 0;
                if (need > 0)                                    std::snprintf(v, sizeof(v), "%s (NIV. %d)", name, need);
                else if (locked)                                 std::snprintf(v, sizeof(v), "%s (DEFI)", name);
                else if (id && IsPerkNew(kind, *id, profile))    std::snprintf(v, sizeof(v), "%s (NOUVEAU)", name);
                else                                             std::snprintf(v, sizeof(v), "%s", name);
                break;
            }
        }
        const Rectangle al = GarageArrowRect(L, i, false);
        DrawArrowPair(al, GarageArrowRect(L, i, true), sel, mouse, kDmGold, fade);
        DrawTextRightFitted(v, static_cast<int>(al.x - 8.0f), static_cast<int>(ty), static_cast<int>(r.width * 0.50f), rowF, 9, locked ? kUi.danger : (sel ? WHITE : kUi.textPrimary), sel, 1, fade);
    }

    // The car on its turntable
    DrawRectangleRec(L.car, WithAlpha(Color{ 11, 14, 27, 255 }, fade));
    if (garage) {
        const float tw = static_cast<float>(garage->width), th = static_cast<float>(garage->height), want = L.car.width / L.car.height;
        const float cw = std::min(tw, th * want), ch = std::min(th, tw / want);
        DrawTexturePro(*garage, { (tw - cw) * 0.5f, (th - ch) * 0.5f, cw, -ch }, L.car, { 0, 0 }, 0.0f, WithAlpha(WHITE, fade));
    }
    DrawRectangleLinesEx(L.car, 1.4f, WithAlpha(kDmGold, fade * 0.7f));
    DrawTextFitted(CarLookName(s.dmVehicleArchetype, c.Full()).c_str(), static_cast<int>(L.car.x + 12.0f), static_cast<int>(L.car.y + 9.0f), static_cast<int>(L.car.width - 24.0f), f12 + 2, 10, WHITE, true, 1, fade);
    const float gearH = static_cast<float>(f12) + 12.0f;
    DrawRectangleRec({ L.car.x + 1.0f, L.car.y + L.car.height - gearH, L.car.width - 2.0f, gearH - 1.0f }, WithAlpha(Color{ 5, 7, 16, 190 }, fade));
    DrawTextFitted(CarLookGear(s.dmVehicleArchetype, c.Full()).c_str(), static_cast<int>(L.car.x + 12.0f), static_cast<int>(L.car.y + L.car.height - gearH + 6.0f), static_cast<int>(L.car.width - 24.0f), f12, 9, kUi.textSecondary, false, 0, fade);

    // Level and what comes next
    const Rectangle n = L.next;
    DrawGlassCard(n, 0.08f, kUi.bgCard, kUi.borderSubtle, kDmGold, true, fade, false);
    const int level = GetDriverLevel(profile.xp), lo = GetXpForLevel(level), hi = GetXpForLevel(level + 1);
    const bool top = level >= kDriverLevelMax;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "NIVEAU %d / %d  -  %s", level, kDriverLevelMax, GetDriverRankTitle(level));
    DrawTextFitted(buf, static_cast<int>(n.x + 14.0f), static_cast<int>(n.y + 10.0f * sc), static_cast<int>(n.width * 0.66f), f12 + 3, 10, kDmGold, true, 1, fade);
    if (top) std::snprintf(buf, sizeof(buf), "TOUT EST DEBLOQUE PAR LES NIVEAUX"); else std::snprintf(buf, sizeof(buf), "%d / %d XP", profile.xp - lo, hi - lo);
    DrawTextRightFitted(buf, static_cast<int>(n.x + n.width - 14.0f), static_cast<int>(n.y + 11.0f * sc), static_cast<int>(n.width * 0.32f), f12, 9, kUi.textSecondary, false, 0, fade);
    DrawSegmentedStatBar({ n.x + 14.0f, n.y + 32.0f * sc, n.width - 28.0f, 7.0f * sc }, top ? 1.0f : static_cast<float>(profile.xp - lo) / static_cast<float>(std::max(1, hi - lo)), 30, kDmGold, fade);
    int shown = 0;
    for (int lv = level + 1; lv <= kDriverLevelMax && shown < 3; ++lv) {
        std::string what;
        for (int i = 0; i < GetPerkTableSize(); ++i) if (GetPerkLevel(i) == lv) what += (what.empty() ? "" : " + ") + GetPerkTableName(i);
        if (what.empty()) continue;
        std::snprintf(buf, sizeof(buf), "Niveau %d : %s", lv, what.c_str());
        DrawTextFitted(buf, static_cast<int>(n.x + 14.0f), static_cast<int>(n.y + (47.0f + 20.0f * static_cast<float>(shown)) * sc), static_cast<int>(n.width - 28.0f), f12, 9, shown == 0 ? WHITE : kUi.textSecondary, false, 0, fade);
        ++shown;
    }

    // What the selected line needs
    std::string foot = "Fleches / souris : regler  |  Entree sur le style : au hasard  |  Echap : retour";
    bool gold = false;
    PerkKind kind{};
    if (const int* id = GaragePerk(c, garageIdx_, kind)) {
        gold = !IsPerkUnlocked(kind, *id, profile);
        if (*id != 0) foot = (gold ? "A DEBLOQUER : " : "DEBLOQUE : ") + GetPerkRule(kind, *id, profile);
        else          foot = "Les autres se debloquent en jouant : niveaux de pilote et defis";
        if (kind == PerkKind::Paint && *id == kPaintFlag) foot += "  |  Le drapeau suit la ligne Pays";
        if (kind == PerkKind::Horn && *id == kHornAnthem) foot += "  |  L'hymne suit la ligne Pays";
    } else if (garageIdx_ == GarCountry) foot = "Pour la peinture DRAPEAU et le klaxon HYMNE NATIONAL";
    else if (garageIdx_ == GarCopy)      foot = "Les trois vehicules prennent tous les reglages de celui-ci";
    DrawTextFitted(foot.c_str(), static_cast<int>(L.bx + 22.0f), static_cast<int>(L.footY + 2.0f), static_cast<int>(L.bw - 44.0f), 12, 9, gold ? kDmGold : kUi.textMuted, false, 0, fade);
}

MenuAction HudAndMenus::UpdateDeathmatchMenu(const ControlInput& input, Settings& s, bool& outClickSfx) {
    outClickSfx = false;
    dmIdx_ = std::clamp(dmIdx_, 0, DmRowCount - 1);
    if (input.menuBack) { outClickSfx = true; return MenuAction::ReturnToMenu; }
    if (input.menuUp)   { dmIdx_ = (dmIdx_ - 1 + DmRowCount) % DmRowCount; outClickSfx = true; }
    if (input.menuDown) { dmIdx_ = (dmIdx_ + 1) % DmRowCount; outClickSfx = true; }

    int  delta   = input.menuRight ? 1 : (input.menuLeft ? -1 : 0);
    bool confirm = input.menuConfirm;

    const DmMenuLayout L = ComputeDmMenuLayout();
    const Vector2 mp = GetMousePosition();
    const bool moved = (Vector2LengthSqr(GetMouseDelta()) > 0.25f);
    const bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    for (int i = 0; i < DmRowCount; ++i) {
        if (!CheckCollisionPointRec(mp, DmMenuRowRect(L, i))) continue;
        if (moved) dmIdx_ = i;
        if (click) {
            dmIdx_ = i;
            outClickSfx = true;
            if (CheckCollisionPointRec(mp, DmMenuArrowRect(L, i, false)))     delta = -1;
            else if (CheckCollisionPointRec(mp, DmMenuArrowRect(L, i, true))) delta = 1;
            else                                                              confirm = true;
        }
        break;
    }

    if (dmIdx_ == DmRowStart) return confirm ? MenuAction::StartDeathmatch : MenuAction::None;
    if (dmIdx_ == DmRowBack)  return confirm ? MenuAction::ReturnToMenu : MenuAction::None;
    if (click && CheckCollisionPointRec(mp, DmMenuCarRect(L))) return MenuAction::OpenGarage;
    if (dmIdx_ == DmRowVehicle && input.menuConfirm && delta == 0) return MenuAction::OpenGarage; // Keyboard and gamepad
    if (confirm && delta == 0) delta = 1;
    if (delta == 0 || !DmRowEnabled(dmIdx_, s.dmFormat)) return MenuAction::None;

    outClickSfx = true;
    switch (dmIdx_) {
        case DmRowVehicle:
            s.dmVehicleArchetype = static_cast<DmArchetype>((static_cast<int>(s.dmVehicleArchetype) + delta + kDmArchetypeCount) % kDmArchetypeCount);
            break;
        case DmRowFormat:
            s.dmFormat = static_cast<DmWinFormat>((static_cast<int>(s.dmFormat) + delta + kDmWinFormatCount) % kDmWinFormatCount);
            break;
        case DmRowTime:  s.dmTimeLimitSec = CyclePreset(s.dmTimeLimitSec, kDmTimePresets, 3, delta); break;
        case DmRowKills: s.dmKillLimit    = CyclePreset(s.dmKillLimit,    kDmKillPresets, 3, delta); break;
        case DmRowBots:  s.dmBotCount     = CyclePreset(s.dmBotCount,     kDmBotPresets,  4, delta); break;
        case DmRowCity:
            CycleCity(s, delta);
            return MenuAction::DmCityChanged;

        case DmRowAmbiance:
            s.dmAmbiance = static_cast<DmAmbiance>((static_cast<int>(s.dmAmbiance) + delta + kDmAmbianceCount) % kDmAmbianceCount);
            return MenuAction::DmCityChanged;
        case DmRowDifficulty:
            s.difficulty = static_cast<AIDifficulty>((static_cast<int>(s.difficulty) + delta + 3) % 3);
            break;
        case DmRowFuncDmg: s.dmFunctionalDamage = !s.dmFunctionalDamage; break;
        default: return MenuAction::None;
    }
    return MenuAction::SettingsChanged;
}

void HudAndMenus::DrawDeathmatchMenu(const Settings& s, bool gamepad, const Texture2D* garage, const PlayerProfile& profile) const {

    const DmMenuLayout L = ComputeDmMenuLayout();
    const float sc = L.m.scale;
    const float fade = overlayFade_;
    const Vector2 mouse = GetMousePosition();

    DrawRectangle(0, 0, static_cast<int>(L.m.sw), static_cast<int>(L.m.sh), WithAlpha(Color{ 5, 6, 16, 110 }, fade));
    DrawGlassCard({ L.bx, L.by, L.bw, L.bh }, 0.04f, Color{ 9, 10, 24, 226 },
                  Color{ kDmPink.r, kDmPink.g, kDmPink.b, 190 }, kDmPink, true, fade, true);
    DrawCrispText("PREPARER LE COMBAT", static_cast<int>(L.bx + 22.0f), static_cast<int>(L.by + std::round(16.0f * sc)),
                  std::clamp(static_cast<int>(std::round(28.0f * sc)), 20, 40), WithAlpha(kDmPink, fade), WithAlpha(BLACK, fade), 2);
    DrawTextFitted("Arene urbaine destructible, chacun pour soi. Un pare-chocs a pointes embroche les pietons et multiplie vos points.",
                   static_cast<int>(L.bx + 24.0f), static_cast<int>(L.by + std::round(56.0f * sc)),
                   static_cast<int>(L.bw - 48.0f), std::clamp(static_cast<int>(std::round(13.0f * sc)), 10, 16), 9,
                   kUi.textSecondary, false, 0, fade);

    static const char* kLabels[DmRowCount] = {
        "Vehicule", "Format", "Duree", "Limite de kills", "Combattants", "Ville",
        "Ambiance", "Niveau des IA", "Degats fonctionnels", "LANCER LE COMBAT", "<<  RETOUR"
    };
    static const char* kDiff[3] = { "FACILE", "NORMALE", "DIFFICILE" };
    const int rowF = std::clamp(static_cast<int>(L.rowH * 0.50f), 11, 18);

    for (int i = 0; i < DmRowCount; ++i) {
        Rectangle r = DmMenuRowRect(L, i);
        const bool sel = (i == dmIdx_);
        const bool hov = CheckCollisionPointRec(mouse, r);
        const float cy = r.y + r.height * 0.5f;
        if (i == DmRowStart || i == DmRowBack) {
            Color ac = (i == DmRowStart) ? kDmPink : kUi.danger;
            unsigned char a = static_cast<unsigned char>(i == DmRowStart ? (sel ? 225 : 110) : (sel ? 80 : 28));
            DrawRectangleRounded(r, 0.22f, 5, WithAlpha(Color{ ac.r, ac.g, ac.b, a }, fade));
            DrawRectangleRoundedLinesEx(r, 0.22f, 5, sel ? 1.6f : 1.0f, WithAlpha(sel ? WHITE : ac, fade));
            DrawCenteredCrisp(kLabels[i], r.x + r.width * 0.5f, cy - static_cast<float>(SnapPixelFont(rowF)) * 0.5f, rowF, WHITE, fade, 1);
            continue;
        }
        const bool enabled = DmRowEnabled(i, s.dmFormat);
        DrawRectangleRounded(r, 0.22f, 5, WithAlpha(sel ? Color{ kDmPink.r, kDmPink.g, kDmPink.b, 54 } : (hov ? kUi.bgRowHover : kUi.bgRow), fade));
        if (sel) {
            DrawRectangleRoundedLinesEx(r, 0.22f, 5, 1.3f, WithAlpha(kDmPink, fade));
            DrawRectangleRounded({ r.x, r.y + 2.0f, 3.5f, r.height - 4.0f }, 0.5f, 4, WithAlpha(kDmPink, fade));
        }
        DrawTextFitted(kLabels[i], static_cast<int>(r.x + 12.0f), static_cast<int>(cy - static_cast<float>(rowF) * 0.5f),
                       static_cast<int>(r.width * 0.42f), rowF, 10,
                       !enabled ? kUi.textMuted : (sel ? WHITE : kUi.textSecondary), sel, 1, fade);
        char v[48];
        switch (i) {
            case DmRowVehicle:    std::snprintf(v, sizeof(v), "%s", DmArchetypeLabel(s.dmVehicleArchetype)); break;

            case DmRowFormat:     std::snprintf(v, sizeof(v), "%s", DmWinFormatLabel(s.dmFormat)); break;
            case DmRowTime:       std::snprintf(v, sizeof(v), "%d MIN", s.dmTimeLimitSec / 60); break;
            case DmRowKills:      std::snprintf(v, sizeof(v), "%d KILLS", s.dmKillLimit); break;
            case DmRowBots:       std::snprintf(v, sizeof(v), "%d VEHICULES", s.dmBotCount); break;
            case DmRowCity:       std::snprintf(v, sizeof(v), "%s #%u", DmCityLabel(s.dmCity), s.dmCitySeed); break; // The number only helps to report a problem
            case DmRowAmbiance:   std::snprintf(v, sizeof(v), "%s", DmAmbianceLabel(s.dmAmbiance)); break;
            case DmRowDifficulty: std::snprintf(v, sizeof(v), "%s", kDiff[std::clamp(static_cast<int>(s.difficulty), 0, 2)]); break;
            default:              std::snprintf(v, sizeof(v), "%s", s.dmFunctionalDamage ? "ACTIFS" : "VISUELS SEULS"); break;
        }
        if (!enabled) std::snprintf(v, sizeof(v), "SANS LIMITE");
        Rectangle al = DmMenuArrowRect(L, i, false);
        if (enabled) DrawArrowPair(al, DmMenuArrowRect(L, i, true), sel, mouse, kDmPink, fade);
        DrawTextRightFitted(v, static_cast<int>(al.x - 8.0f), static_cast<int>(cy - static_cast<float>(rowF) * 0.5f),
                            static_cast<int>(r.width * 0.44f), rowF, 10,
                            enabled ? (sel ? WHITE : kUi.textPrimary) : kUi.textMuted, sel && enabled, 1, fade);
    }

    // Right column: the car on its turntable, archetype sheet + city plan, controls
    const float rx = L.bx + L.leftW + 6.0f;
    const float rw = L.bw - L.leftW - 26.0f;
    const float top = L.listY;
    const float bottom = L.by + L.bh - std::round(30.0f * sc);
    const float ctrlH = std::round(66.0f * sc);
    const Rectangle carBox = DmMenuCarRect(L);
    const float carH  = carBox.height;
    const DmArchetypeSpec& a = kDM.archetypes[static_cast<int>(s.dmVehicleArchetype)];
    const int f12 = std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 17);
    DrawRectangleRec(carBox, WithAlpha(Color{ 11, 14, 27, 255 }, fade));
    if (garage) {
        const float tw = static_cast<float>(garage->width), th = static_cast<float>(garage->height);
        const float cropW = std::min(tw, th * carBox.width / carBox.height);
        DrawTexturePro(*garage, { (tw - cropW) * 0.5f, 0.0f, cropW, -th }, carBox, { 0, 0 }, 0.0f, WithAlpha(WHITE, fade));
    }
    const bool overCar = CheckCollisionPointRec(mouse, carBox), fresh = GetNewPerks(profile) != 0;
    DrawRectangleLinesEx(carBox, overCar ? 2.4f : 1.4f, WithAlpha(overCar ? kDmGold : kDmCyan, fade * (overCar ? 1.0f : 0.7f)));
    const float gw = std::round(126.0f * sc), gh = std::round(20.0f * sc);
    DrawPillBadge({ rx + rw - gw - 10.0f, top + 30.0f * sc, gw, gh }, fresh ? "GARAGE : NOUVEAU" : "GARAGE  >>", 12, fresh || overCar ? Color{ 150, 104, 16, 240 } : Color{ 34, 40, 56, 230 }, kDmGold, WHITE, fade);
    DrawTextFitted(CarLookName(s.dmVehicleArchetype, s.FullLook()).c_str(), static_cast<int>(rx + 12.0f), static_cast<int>(top + 9.0f),
                   static_cast<int>(rw - 24.0f), f12 + 2, 10, WHITE, true, 1, fade);
    const float gearH = static_cast<float>(f12) + 12.0f;
    DrawRectangleRec({ rx + 1.0f, top + carH - gearH, rw - 2.0f, gearH - 1.0f }, WithAlpha(Color{ 5, 7, 16, 190 }, fade));
    DrawTextFitted(CarLookGear(s.dmVehicleArchetype, s.FullLook()).c_str(), static_cast<int>(rx + 12.0f), static_cast<int>(top + carH - gearH + 6.0f),
                   static_cast<int>(rw - 24.0f), f12, 9, kUi.textSecondary, false, 0, fade);

    const float midY = top + carH + 8.0f;
    const float midH = std::max(90.0f, bottom - ctrlH - 8.0f - midY);
    const float planW = std::min(midH, rw * 0.42f), cw = rw - planW - 8.0f;
    DrawGlassCard({ rx, midY, cw, midH }, 0.07f, kUi.bgCard, kUi.borderSubtle, kDmCyan, true, fade, false);
    DrawTextFitted(a.name, static_cast<int>(rx + 12.0f), static_cast<int>(midY + 9.0f), static_cast<int>(cw * 0.64f), f12 + 4, 11, kDmCyan, true, 1, fade);
    char hpTxt[32];
    std::snprintf(hpTxt, sizeof(hpTxt), "%.0f PV", a.maxHp);
    DrawTextRightFitted(hpTxt, static_cast<int>(rx + cw - 12.0f), static_cast<int>(midY + 10.0f), 90, f12 + 2, 10, kUi.success, true, 1, fade);
    const float st[4] = { a.statSpeed, a.statArmor, a.statRam, a.statHandling };
    static const char* kStat[4] = { "Vitesse", "Blindage", "Impact", "Maniabilite" };
    const float barsY = midY + 14.0f + 20.0f * sc;
    const float barStep = std::max(12.0f, (midY + midH - 8.0f - barsY) / 4.0f);
    for (int k = 0; k < 4; ++k) {
        const float y = barsY + static_cast<float>(k) * barStep;
        DrawTextFitted(kStat[k], static_cast<int>(rx + 12.0f), static_cast<int>(y + (barStep - static_cast<float>(f12)) * 0.5f),
                       static_cast<int>(cw * 0.36f), f12, 9, kUi.textSecondary, false, 0, fade);
        DrawSegmentedStatBar({ rx + cw * 0.42f, y + (barStep - 9.0f) * 0.5f, cw * 0.52f, 9.0f }, st[k], 10, k == 1 ? kUi.success : (k == 2 ? kDmOrange : kDmCyan), fade);
    }
    DrawCityPlan({ rx + cw + 8.0f, midY, planW, midH }, s.dmCity, s.dmCitySeed);

    DrawGlassCard({ rx, bottom - ctrlH, rw, ctrlH }, 0.10f, kUi.bgSubCard, kUi.borderSubtle, Color{ 0, 0, 0, 0 }, false, fade, false);
    auto key = [&](GameAction act) { return ActionLabel(s, act, gamepad); };
    const std::string help[3] = {
        key(GameAction::FirePrimary) + " : gatling  |  " + key(GameAction::FireSecondary) + " : arme speciale  |  " + key(GameAction::Nitro) + " : nitro + capacite " + kDM.archetypes[static_cast<int>(s.dmVehicleArchetype)].ability,
        key(GameAction::Flares) + " : leurres anti-missile  |  " + key(GameAction::Handbrake) + " : frein a main  |  " + key(GameAction::Horn) + " : klaxon",
        key(GameAction::Camera) + " : camera  |  " + key(GameAction::LookBack) + " : derriere  |  " + key(GameAction::Throttle) + " / " + key(GameAction::Brake) + " : gaz, frein"
    };
    for (int k = 0; k < 3; ++k) {
        DrawTextFitted(help[k].c_str(), static_cast<int>(rx + 12.0f),
                       static_cast<int>(bottom - ctrlH + ctrlH * (0.12f + 0.29f * static_cast<float>(k))),
                       static_cast<int>(rw - 24.0f), 12, 9, kUi.textSecondary, false, 0, fade);
    }
    DrawTextFitted(dmIdx_ == DmRowVehicle ? "Fleches : changer de vehicule  |  Entree, ou clic sur la voiture : Garage  |  Echap : retour" : "Fleches / souris : regler  |  Clic sur la voiture : Garage  |  Echap : retour",
                   static_cast<int>(L.bx + 22.0f), static_cast<int>(L.by + L.bh - std::round(22.0f * sc)),
                   static_cast<int>(L.bw - 44.0f), 12, 9, kUi.textMuted, false, 0, fade);
}

// ============================================================================
// Combat HUD
// ============================================================================

void HudAndMenus::DrawDeathmatchHUD(const DeathmatchWorld& dm, const CityArena& arena,
                                    const Settings& settings, const Camera3D& camera,
                                    bool gamepad, const Texture2D* mirrorTex, const NetSession* net) const {
    if (dm.GetCars().empty()) return;
    const UiMetrics m = ComputeUiMetrics();
    const float sc = m.scale;
    const DmCar& p = dm.GetPlayer();
    const float t  = dm.GetMatchTime();
    const int   f12 = std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 16);
    const int   f14 = std::clamp(static_cast<int>(std::round(14.0f * sc)), 11, 20);
    char buf[96];
    const float mirrorBottom = DrawRearviewMirror(mirrorTex);
    float announceY = m.sh * 0.20f;
    // Start line and end of the match: the renderer takes the colours away, this lowers the light behind the big text
    if (const float grey = GreyAmount(dm); grey > 0.0f) DrawRectangle(0, 0, static_cast<int>(m.sw), static_cast<int>(m.sh), WithAlpha(Color{ 16, 18, 24, 255 }, grey * (settings.postProcessing ? 0.34f : 0.58f)));

    // --- One event at a time, the most pressing one: a line under the clock, and a mark towards the place
    struct { char text[64] = ""; Color color = WHITE; Vector3 at{}; bool placed = false; } event;
    const DmCar* prize = nullptr; // Rival with a price on their head: marked all the time, whatever the event
    {
        auto put = [&](Color c, const char* fmt, auto... args) { std::snprintf(event.text, sizeof(event.text), fmt, args...); event.color = c; };
        auto place = [&](Color c, const char* label, Vector3 wp) { put(c, "%s  %.0f m", label, Vector3Distance(p.pos, wp)); event.at = wp; event.placed = true; };
        const int mw = dm.GetMostWantedId();
        const DmCar* hunted = (mw >= 0 && mw < static_cast<int>(dm.GetCars().size())) ? &dm.GetCars()[static_cast<size_t>(mw)] : nullptr;
        if (hunted && mw != p.id && hunted->alive && hunted->ghostTimer <= 0.0f) prize = hunted;
        const DmTrafficUnit* carrier = dm.GetCarrier();
        if (dm.IsQuakeOn()) {
            const Vector3 q = dm.GetQuakePos();
            place(kDmOrange, dm.GetQuakeWarning() > 0.0f ? "SEISME IMMINENT" : "SEISME", { q.x, q.y + 14.0f, q.z });
        }
        else if (dm.IsOvertime())          put(kDmPink, "ZONE %.0f m", dm.GetOvertimeRadius());
        else if (carrier && !(dm.IsOrbitalDropActive() && dm.GetOrbitalWeapon() == DmWeaponKind::OrbitalStrike)) place(kDmGold, carrier->isTanker ? "CITERNE EN OR" : "CONVOI", { carrier->pos.x, carrier->pos.y + 5.5f, carrier->pos.z });
        else if (dm.IsOrbitalDropActive()) { const Vector3 o = dm.GetOrbitalDropPos(); place(kDmGold, dm.GetOrbitalWeapon() == DmWeaponKind::OrbitalStrike ? "FRAPPE ORBITALE" : "SUPER-ARME", { o.x, o.y + 6.0f, o.z }); }
        else if (dm.IsTankerActive())      { const Vector3 o = dm.GetTankerPos(); place(kDmOrange, "CITERNE", { o.x, o.y + 5.5f, o.z }); }
        else if (dm.GetOverdrive() > 0.0f) put(Color{ 96, 186, 255, 255 }, "NITRO ILLIMITEE  %.0f s", std::ceil(dm.GetOverdrive()));
        else if (dm.IsBlackoutActive())    put(Color{ 178, 110, 255, 255 }, "BLACKOUT  %.0f s", std::ceil(dm.GetBlackoutRemaining()));
        else if (hunted && mw == p.id)     put(kDmGold, "%s", "VOTRE TETE EST MISE A PRIX");
        else if (prize)                    { place(kDmGold, ("PRIME : " + prize->driverName).c_str(), prize->pos); event.placed = false; }
    }
    auto mark = [&](Vector3 wp, Color c) {
        Vector2 sp{};
        const float mg = 60.0f * sc;
        if (ProjectToScreen(wp, camera, sp) && sp.x >= mg && sp.x <= m.sw - mg && sp.y >= mg * 1.6f && sp.y <= m.sh - mg * 2.4f) { DrawPoly(sp, 4, 7.0f * sc, 0.0f, c); return; }
        // Off screen: arrow on an ellipse around the center, pointing to the target
        const Vector3 d = Vector3Subtract(wp, camera.position), cf = Vector3Normalize(Vector3Subtract(camera.target, camera.position)), cr = Vector3Normalize(Vector3CrossProduct(cf, Vector3{ 0, 1, 0 }));
        const float   ang = std::atan2(Vector3DotProduct(d, cr), Vector3DotProduct(d, cf));
        const Vector2 dir{ std::sin(ang), -std::cos(ang) };
        sp = { m.sw * 0.5f + dir.x * m.sw * 0.36f, m.sh * 0.5f + dir.y * m.sh * 0.30f };
        const Vector2 tip{ sp.x + dir.x * 14.0f * sc, sp.y + dir.y * 14.0f * sc }, n{ -dir.y * 8.0f * sc, dir.x * 8.0f * sc };
        DrawTriangle(tip, { sp.x - n.x, sp.y - n.y }, { sp.x + n.x, sp.y + n.y }, c);
        DrawTriangle(tip, { sp.x + n.x, sp.y + n.y }, { sp.x - n.x, sp.y - n.y }, c);
    };

    // --- World-anchored markers: names, aim lock, missile lock
    if (p.alive && !dm.IsMatchOver()) {
        for (const auto& c : dm.GetCars()) {
            if (c.id == p.id || !c.alive || c.ghostTimer > 0.0f) continue;
            float d = Vector3Distance(p.pos, c.pos);
            const bool locked = (p.aimbotHasTarget && p.aimbotTargetId == c.id) || p.missileLockId == c.id;
            if (!locked && (d > kDM.nameplateRange || !settings.showDriverNames)) continue;
            Vector2 sp{};
            if (!ProjectToScreen({ c.pos.x, c.pos.y + 3.0f, c.pos.z }, camera, sp)) continue;
            if (sp.x < -40.0f || sp.x > m.sw + 40.0f || sp.y < -20.0f || sp.y > m.sh) continue;
            float hitDist = 0.0f; int hitIdx = -1;
            if (!locked && arena.RaycastLOS({ p.pos.x, p.pos.y + 1.4f, p.pos.z }, { c.pos.x, c.pos.y + 1.4f, c.pos.z }, hitDist, hitIdx)) continue;
            // Name and health, only for the target and the cars close by: the outline says where the others are
            const float a    = locked ? 1.0f : std::clamp((kDM.nameplateRange - d) / 15.0f, 0.0f, 0.95f);
            const float zoom = std::clamp(1.1f - d / 220.0f, 0.70f, 1.0f) * sc;
            const int   fs   = std::clamp(static_cast<int>(std::round(15.0f * zoom)), 10, 22);
            const Color nc   = c.mostWanted ? kDmGold : (c.isRemoteHuman ? kDmCyan : WHITE);
            const float bw   = std::round(74.0f * zoom), bh = std::max(3.0f, std::round(4.0f * zoom)), hy = std::round(sp.y - bh - 4.0f);
            DrawCenteredCrisp(c.driverName.c_str(), sp.x, hy - static_cast<float>(SnapPixelFont(fs)) - 3.0f, fs, nc, a, 1);
            DrawRectangle(static_cast<int>(sp.x - bw * 0.5f) - 1, static_cast<int>(hy) - 1, static_cast<int>(bw) + 2, static_cast<int>(bh) + 2, Color{ 6, 9, 18, static_cast<unsigned char>(190.0f * a) });
            DrawRectangle(static_cast<int>(sp.x - bw * 0.5f), static_cast<int>(hy), static_cast<int>(bw * c.GetHpFrac()), static_cast<int>(bh), WithAlpha(DmHpColor(c.GetHpFrac()), a));
        }
        if (event.placed) mark(event.at, event.color);
        if (prize) mark({ prize->pos.x, prize->pos.y + 5.0f, prize->pos.z }, kDmGold);
        // Name of the closest weapon
        {
            Vector3 best{}; DmWeaponKind bw = DmWeaponKind::None; float bd = 45.0f;
            auto offer = [&](Vector3 at, DmWeaponKind w) {
                const float d = Vector3Distance(p.pos, at);
                if (d < bd && d > 5.0f && std::fabs(at.y - p.pos.y) < 4.0f) { bd = d; best = at; bw = w; }
            };
            for (const auto& pd : arena.GetPads()) if (pd.kind == CityPadKind::Weapon && pd.cooldown <= 0.0f) offer(pd.pos, pd.weapon);
            for (const auto& orb : dm.GetWreckOrbs()) if (orb.weapon != DmWeaponKind::None) offer(orb.pos, orb.weapon);
            Vector2 sp{};
            float hd = 0.0f; int hb = -1;
            if (bw != DmWeaponKind::None && ProjectToScreen({ best.x, best.y + 3.3f, best.z }, camera, sp) && !arena.RaycastLOS({ p.pos.x, p.pos.y + 1.4f, p.pos.z }, { best.x, best.y + 1.6f, best.z }, hd, hb))
                DrawCenteredCrisp(DmWeaponShort(bw), sp.x, sp.y, f12, DmWeaponColor(bw), std::clamp((48.0f - bd) / 10.0f, 0.0f, 1.0f), 1);
        }

        // Reticle: where the turret points, or bracket on the semi-aimbot target
        Vector3 aim = Vector3Add(Vector3Add(p.pos, Vector3{ 0.0f, 1.5f, 0.0f }), Vector3Scale(p.GetForward(), 60.0f));
        Vector2 rp{ m.sw * 0.5f, m.sh * 0.46f };
        ProjectToScreen(aim, camera, rp);
        const bool hot = (p.overheatTimer > 0.0f);
        Color rc = hot ? kUi.danger : (p.aimbotHasTarget ? kDmPink : Color{ 220, 246, 255, 235 });
        const float rr = 13.0f * sc;
        const float spread = rr * (1.0f + p.gatlingHeat * 0.006f);
        for (int k = 0; k < 4; ++k) {
            float ang = static_cast<float>(k) * PI * 0.5f;
            Vector2 d{ std::cos(ang), std::sin(ang) };
            DrawLineEx({ rp.x + d.x * spread * 0.55f, rp.y + d.y * spread * 0.55f }, { rp.x + d.x * spread * 1.25f, rp.y + d.y * spread * 1.25f }, 2.0f, rc);
        }
        DrawCircleV(rp, 1.8f, rc);
        // Heat ring around the reticle
        DrawRing(rp, rr * 1.55f, rr * 1.72f, -90.0f, -90.0f + 3.6f * std::clamp(p.gatlingHeat, 0.0f, 100.0f), 32,
                 WithAlpha(hot ? kUi.danger : (p.gatlingHeat > 70.0f ? kUi.warning : kDmCyan), 0.85f));
        if (hot) DrawCenteredCrisp("SURCHAUFFE", rp.x, rp.y + rr * 2.1f, f12, kUi.danger, 1.0f, 1);
        if (p.aimbotHasTarget) {
            Vector2 tp{};
            if (ProjectToScreen({ p.aimbotTargetPos.x, p.aimbotTargetPos.y, p.aimbotTargetPos.z }, camera, tp)) {
                float d = std::max(6.0f, Vector3Distance(camera.position, p.aimbotTargetPos));
                float half = std::clamp(1100.0f * sc / d, 14.0f, 70.0f);
                DrawBracket({ tp.x - half, tp.y - half * 0.72f, half * 2.0f, half * 1.44f }, half * 0.42f, 2.0f, kDmPink);
            }
        }
        // Car that the harpoon would catch
        if (p.archetype == DmArchetype::ArmoredMuscle && p.alive && p.abilityCd <= 0.0f && p.empTimer <= 0.0f) {
            const int hk = dm.FindHookTarget(p, arena);
            Vector2 hs{};
            const Vector3 hp = hk >= 0 ? dm.GetCars()[static_cast<size_t>(hk)].pos : Vector3{};
            if (hk >= 0 && ProjectToScreen({ hp.x, hp.y + 0.9f, hp.z }, camera, hs)) {
                const float r = (30.0f + 3.0f * std::sin(t * 9.0f)) * sc;
                for (int k = 0; k < 4; ++k) DrawRing(hs, r, r + 4.0f * sc, 90.0f * static_cast<float>(k) - 24.0f + t * 40.0f, 90.0f * static_cast<float>(k) + 24.0f + t * 40.0f, 10, Color{ 255, 176, 64, 235 });
                DrawCenteredCrisp(("HARPON : " + ActionLabel(settings, GameAction::Nitro, gamepad)).c_str(), hs.x, hs.y + r + 6.0f * sc, f12, Color{ 255, 176, 64, 255 }, 1.0f, 1);
            }
            if (p.hookArm > 0.0f && hk < 0) DrawCenteredCrisp("HARPON ARME : APPROCHEZ UNE VOITURE", m.sw * 0.5f, m.sh * 0.63f, f14, Color{ 255, 176, 64, 255 }, 0.75f + 0.25f * std::sin(t * 12.0f), 1);
        }
        if (p.missileLockId >= 0 && p.missileLockId < static_cast<int>(dm.GetCars().size())) {
            const DmCar& tg = dm.GetCars()[static_cast<size_t>(p.missileLockId)];
            Vector2 tp{};
            if (ProjectToScreen({ tg.pos.x, tg.pos.y + 1.0f, tg.pos.z }, camera, tp)) {
                const bool full = (p.missileLockProg >= 1.0f);
                float r = (full ? 26.0f : 26.0f + 34.0f * (1.0f - p.missileLockProg)) * sc;
                DrawPolyLinesEx(tp, 4, r, full ? 45.0f : t * 160.0f, 2.4f, full ? kUi.danger : kUi.warning);
            }
        }
        // Red arcs around the center: where the incoming fire comes from
        {
            const Vector2 mid{ m.sw * 0.5f, m.sh * 0.5f };
            const Vector3 cf = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
            const Vector3 cr = Vector3Normalize(Vector3CrossProduct(cf, Vector3{ 0, 1, 0 }));
            const float   R  = m.sh * 0.25f;
            for (const auto& h : dm.GetHitIndicators()) {
                const Vector3 dv = Vector3Subtract(h.from, p.pos);
                const float ang = std::atan2(Vector3DotProduct(dv, cr), dv.x * cf.x + dv.z * cf.z); // 0 = ahead, + = right
                const float deg = ang * RAD2DEG - 90.0f;
                const float al  = std::clamp(h.life * 1.6f, 0.0f, 1.0f);
                const float th  = (5.0f + 9.0f * h.power) * sc;
                DrawRing(mid, R - 2.0f, R + th + 2.0f, deg - 21.0f, deg + 21.0f, 20, Color{ 0, 0, 0, static_cast<unsigned char>(90.0f * al) });
                DrawRing(mid, R, R + th * 0.55f, deg - 20.0f, deg + 20.0f, 20, Color{ 255, 52, 56, static_cast<unsigned char>(190.0f * al) });
                DrawRing(mid, R, R + th, deg - 11.0f, deg + 11.0f, 14, Color{ 255, 70, 60, static_cast<unsigned char>(240.0f * al) });
                const Vector2 dir{ std::sin(ang), -std::cos(ang) }, n{ -dir.y, dir.x };
                const float t0 = R + th + 4.0f * sc, t1 = t0 + 13.0f * sc, hw = 10.0f * sc;
                DrawTriangle({ mid.x + dir.x * t1, mid.y + dir.y * t1 }, { mid.x + dir.x * t0 - n.x * hw, mid.y + dir.y * t0 - n.y * hw },
                             { mid.x + dir.x * t0 + n.x * hw, mid.y + dir.y * t0 + n.y * hw }, Color{ 255, 84, 66, static_cast<unsigned char>(240.0f * al) });
            }
        }
        if (dm.IsHitMarkerActive()) {
            for (int k = 0; k < 4; ++k) {
                float ang = PI * 0.25f + static_cast<float>(k) * PI * 0.5f;
                Vector2 d{ std::cos(ang), std::sin(ang) };
                DrawLineEx({ rp.x + d.x * 7.0f * sc, rp.y + d.y * 7.0f * sc }, { rp.x + d.x * 15.0f * sc, rp.y + d.y * 15.0f * sc }, 2.6f, dm.IsWeakPointHit() ? Color{ 255, 170, 40, 255 } : WHITE);
            }
            if (dm.IsWeakPointHit()) DrawCenteredCrisp("POINT FAIBLE", rp.x, rp.y - 38.0f * sc, f12, Color{ 255, 170, 40, 255 }, 1.0f, 1);
        }
    }

    // --- Top center: clock, and the event of the moment
    {
        const bool ot = dm.IsOvertime();
        const bool noClock = (dm.GetFormat() == DmWinFormat::KillsOnly && !ot);
        const float rem = std::max(0.0f, dm.GetTimeRemaining());
        const int   s   = noClock ? static_cast<int>(t) : static_cast<int>(std::ceil(rem));
        if (ot) std::snprintf(buf, sizeof(buf), "MORT SUBITE");
        else    std::snprintf(buf, sizeof(buf), "%d:%02d", s / 60, s % 60);
        const int   fs = std::clamp(static_cast<int>(std::round(24.0f * sc)), 18, 36);
        const float w = std::max(104.0f * sc, static_cast<float>(UiMeasureText(buf, fs)) + 26.0f * sc), h = std::round(36.0f * sc);
        const float y = (mirrorBottom > 0.0f) ? mirrorBottom + 6.0f : m.pad;
        const bool  late = !noClock && !ot && rem < 30.0f;
        const float beat = (!noClock && !ot && rem < 10.0f) ? (0.6f + 0.4f * std::fabs(std::sin(t * PI))) : 1.0f;
        DrawRectangleRounded({ (m.sw - w) * 0.5f, y, w, h }, 0.25f, 5, kHudPlate);
        DrawCenteredCrisp(buf, m.sw * 0.5f, y + (h - static_cast<float>(SnapPixelFont(fs))) * 0.5f, fs, WithAlpha(ot ? kDmPink : (late ? kUi.danger : WHITE), beat), 1.0f, 1);
        float by = y + h + 5.0f * sc;
        if (event.text[0]) {
            DrawCenteredCrisp(event.text, m.sw * 0.5f, by, f14, event.color, 1.0f, 1);
            by += static_cast<float>(SnapPixelFont(f14)) + 5.0f * sc;
        }
        announceY = std::max(announceY, by + 8.0f * sc);
    }

    // --- Top left: rank and kills. The whole table while the key is held
    {
        const float x = m.pad, y = m.pad, h = std::round(36.0f * sc);
        const int   total = static_cast<int>(dm.GetCars().size()), fb = std::clamp(static_cast<int>(std::round(18.0f * sc)), 14, 28);
        char place[24];
        std::snprintf(place, sizeof(place), "%d%s / %d", p.rank, p.rank == 1 ? "er" : "e", total);
        if (dm.GetFormat() == DmWinFormat::TimeOnly) std::snprintf(buf, sizeof(buf), "%d PTS", p.score);
        else                                         std::snprintf(buf, sizeof(buf), "%d / %d K", p.kills, dm.GetKillLimit());
        if (!showScores) {
            const float w0 = static_cast<float>(UiMeasureText(place, fb)), w1 = static_cast<float>(UiMeasureText(buf, f14));
            DrawRectangleRounded({ x, y, w0 + w1 + 42.0f * sc, h }, 0.25f, 5, kHudPlate);
            DrawCrispText(place, static_cast<int>(x + 12.0f * sc), static_cast<int>(y + (h - static_cast<float>(SnapPixelFont(fb))) * 0.5f), fb, p.rank == 1 ? kDmGold : WHITE, BLACK, 1);
            DrawCrispText(buf, static_cast<int>(x + w0 + 30.0f * sc), static_cast<int>(y + (h - static_cast<float>(SnapPixelFont(f14))) * 0.5f), f14, kUi.textSecondary, BLACK, 1);
        } else {
            const auto  st = DmStandings(dm);
            const float w = std::round(330.0f * sc), rh = std::round(21.0f * sc), th = rh * static_cast<float>(st.size() + 1) + 12.0f;
            const char* heads[4] = { "K", "M", "A", "PTS" };
            const float cols[4]  = { w - 150.0f * sc, w - 114.0f * sc, w - 78.0f * sc, w - 12.0f };
            DrawRectangleRounded({ x, y, w, th }, 0.05f, 5, Color{ 8, 11, 22, 226 });
            UiDrawText("CLASSEMENT", static_cast<int>(x + 10.0f), static_cast<int>(y + 7.0f), 10, kUi.textMuted);
            for (int k = 0; k < 4; ++k) DrawTextRightFitted(heads[k], static_cast<int>(x + cols[k]), static_cast<int>(y + 7.0f), 40, 10, 10, kUi.textMuted);
            for (size_t i = 0; i < st.size(); ++i) {
                const DmCar& c = *st[i];
                const float  ry = y + 5.0f + rh * static_cast<float>(i + 1);
                const bool   me = c.id == p.id;
                if (me) DrawRectangleRounded({ x + 4.0f, ry, w - 8.0f, rh - 2.0f }, 0.3f, 4, Color{ kDmPink.r, kDmPink.g, kDmPink.b, 66 });
                const Color tc = me ? WHITE : (c.alive ? kUi.textPrimary : kUi.textMuted);
                char l[24];
                std::snprintf(l, sizeof(l), "%d", c.rank);
                UiDrawText(l, static_cast<int>(x + 10.0f), static_cast<int>(ry + 4.0f), f12, c.rank == 1 ? kDmGold : tc);
                DrawTextFitted(c.driverName.c_str(), static_cast<int>(x + 32.0f * sc), static_cast<int>(ry + 4.0f), static_cast<int>(w - 212.0f * sc), f12, 9, c.mostWanted ? kDmGold : tc);
                const int v[4] = { c.kills, c.deaths, c.assists, c.score };
                for (int k = 0; k < 4; ++k) {
                    std::snprintf(l, sizeof(l), "%d", v[k]);
                    DrawTextRightFitted(l, static_cast<int>(x + cols[k]), static_cast<int>(ry + 4.0f), 60, f12, 9, tc);
                }
            }
        }
        hudDrawnThisFrame_ = true;
    }

    // --- Top right: the last kill. The others come back with the table
    {
        float y = m.pad;
        const auto& kf = dm.GetKillfeed();
        const int n = static_cast<int>(kf.size());
        const int first = std::max(0, n - (showScores ? 5 : 1));
        for (int i = n - 1; i >= first; --i) {
            const auto& e = kf[static_cast<size_t>(i)];
            const float a = std::clamp(e.timer / 0.8f, 0.0f, 1.0f);
            const char* killer = e.killer.c_str();
            int wK = UiMeasureText(killer, f12), wV = UiMeasureText(e.victim.c_str(), f12);
            char mid[40];
            std::snprintf(mid, sizeof(mid), "  %s  ", e.weapon.c_str());
            int wM = UiMeasureText(mid, 10);
            float w = static_cast<float>(wK + wV + wM) + 20.0f, h = std::round(21.0f * sc);
            float x = m.sw - w - m.pad;
            Color wc = e.isBounty ? kDmGold : (e.isEnv ? kDmOrange : kDmCyan);
            DrawRectangleRounded({ x, y, w, h }, 0.3f, 4, WithAlpha(kUi.bgPanel, a));
            if (e.isBounty) DrawRectangleRoundedLinesEx({ x, y, w, h }, 0.3f, 4, 1.2f, WithAlpha(kDmGold, a));
            int tx = static_cast<int>(x + 10.0f), ty = static_cast<int>(y + (h - static_cast<float>(SnapPixelFont(f12))) * 0.5f);
            auto nameCol = [&](const std::string& nm) { return nm == p.driverName ? kDmPink : kUi.textPrimary; };
            UiDrawText(killer, tx, ty, f12, WithAlpha(nameCol(e.killer), a));
            UiDrawText(mid, tx + wK, ty + 1, 10, WithAlpha(wc, a));
            UiDrawText(e.victim.c_str(), tx + wK + wM, ty, f12, WithAlpha(nameCol(e.victim), a));
            y += h + 4.0f;
        }
        toastAnchorY_ = y + 4.0f;
    }

    // --- Bottom left: heading-up radar
    {
        const float size = std::round(172.0f * sc);
        const float x = m.pad, y = m.sh - size - m.pad;
        const float cx = x + size * 0.5f, cy = y + size * 0.5f;
        // Close view when stopped, wide view at full speed: what matters is always a few seconds ahead
        const float top   = kDM.archetypes[static_cast<int>(p.archetype)].topSpeed;
        const float want  = kDM.mapRangeSlow + (kDM.mapRangeFast - kDM.mapRangeSlow) * std::clamp(std::fabs(p.forwardSpeed) / top, 0.0f, 1.0f);
        mapRange_ += (want - mapRange_) * std::min(1.0f, 2.2f * std::min(GetFrameTime(), 0.05f));
        const float range = mapRange_;
        const float k = size * 0.5f / range;
        const Vector3 f = p.GetForward(), r = p.GetRight();
        auto toMap = [&](float wx, float wz) {
            float dx = wx - p.pos.x, dz = wz - p.pos.z;
            return Vector2{ cx + (dx * r.x + dz * r.z) * k, cy - (dx * f.x + dz * f.z) * k };
        };
        DrawGlassCard({ x, y, size, size }, 0.06f, Color{ 6, 9, 18, 218 }, Color{ kDmCyan.r, kDmCyan.g, kDmCyan.b, 150 }, Color{ 0, 0, 0, 0 }, false, 1.0f, true);
        BeginScissorMode(static_cast<int>(x + 2.0f), static_cast<int>(y + 2.0f), static_cast<int>(size - 4.0f), static_cast<int>(size - 4.0f));
        DrawCityMap(arena, k, range * 2.1f, p.pos, { x, y, size, size }, toMap);
        if (dm.IsOvertime()) {
            Vector2 c = toMap(0.0f, 0.0f);
            DrawCircleLinesV(c, dm.GetOvertimeRadius() * k, kDmPink);
            DrawCircleLinesV(c, dm.GetOvertimeRadius() * k + 1.0f, kDmPink);
        }
        if (dm.IsQuakeOn()) {
            const Vector2 q = toMap(dm.GetQuakePos().x, dm.GetQuakePos().z);
            DrawCircleV(q, kDM.quakeRadius * k, Color{ 255, 120, 40, static_cast<unsigned char>(46 + 30 * std::sin(t * 9.0f)) });
            DrawCircleLinesV(q, kDM.quakeRadius * k, kDmOrange);
        }
        for (const auto& z : dm.GetStrike()) { // Circles of the orbital strike
            const float left = z.at - dm.GetStrikeTime();
            if (left < -0.6f) continue;
            const Vector2 q = toMap(z.pos.x, z.pos.z);
            const float   zr = std::max(3.0f, kDM.strikeRadius * k);
            DrawCircleV(q, zr, z.done ? Color{ 255, 220, 160, 230 } : Color{ 255, 46, 24, static_cast<unsigned char>(110 + 60 * std::sin(t * 14.0f)) });
            DrawCircleLinesV(q, zr, Color{ 255, 90, 50, 255 });
        }
        for (const auto& pr : dm.GetProjectiles()) if (pr.active && pr.picked && pr.shell >= 0) { // Shells of the mortar
            const Vector2 q = toMap(pr.goal.x, pr.goal.z);
            DrawCircleV(q, std::max(3.0f, kDM.mortarSplashRadius * k), Color{ 255, 46, 24, static_cast<unsigned char>(pr.frozen ? 200 : 110 + 60 * std::sin(t * 14.0f)) });
        }
        // Level relative to the player: triangle up (above) / down (below), another shape on the same level
        auto levelMark = [&](Vector2 q, float dy, Color c, float s) {
            if (dy > kDM.mapLevelGap)       DrawTriangle({ q.x, q.y - 5.0f * s }, { q.x - 4.0f * s, q.y + 3.0f * s }, { q.x + 4.0f * s, q.y + 3.0f * s }, c);
            else if (dy < -kDM.mapLevelGap) DrawTriangle({ q.x, q.y + 5.0f * s }, { q.x + 4.0f * s, q.y - 3.0f * s }, { q.x - 4.0f * s, q.y - 3.0f * s }, c);
            else return false;
            return true;
        };
        for (const auto& pd : arena.GetPads()) {
            if (pd.cooldown > 0.0f) continue;
            const Vector2 q = toMap(pd.pos.x, pd.pos.z);
            const Color c = (pd.kind == CityPadKind::Weapon) ? DmWeaponColor(pd.weapon) : kUi.success;
            if (!levelMark(q, pd.pos.y - p.pos.y, c, 1.1f)) DrawRectangle(static_cast<int>(q.x - 3.0f), static_cast<int>(q.y - 3.0f), 6, 6, c);
        }
        for (const auto& mi : dm.GetMines()) {
            if (mi.ownerId == p.id) DrawCircleV(toMap(mi.pos.x, mi.pos.z), 2.2f, kUi.warning);
        }
        for (const auto& c : dm.GetCars()) {
            if (c.id == p.id || !c.alive || c.ghostTimer > 0.0f) continue;
            Vector2 q = toMap(c.pos.x, c.pos.z);
            Color cc = c.potatoTimer > 0.0f && std::fmod(t, 0.3f) < 0.15f ? WHITE : c.mostWanted ? kDmGold : kUi.danger;
            if (!levelMark(q, c.pos.y - p.pos.y, cc, 1.0f)) DrawCircleV(q, 3.6f, cc);
        }
        auto edgeBlip = [&](Vector3 wp, Color c) {
            Vector2 q = toMap(wp.x, wp.z);
            q.x = std::clamp(q.x, x + 7.0f, x + size - 7.0f);
            q.y = std::clamp(q.y, y + 7.0f, y + size - 7.0f);
            DrawPoly(q, 4, 6.0f, 0.0f, c);
        };
        for (const auto& pr : dm.GetProjectiles()) if (pr.active && pr.kind == DmWeaponKind::HomingMissiles && pr.targetCarId == p.id && pr.decoyFlareId < 0) edgeBlip(pr.pos, std::sin(static_cast<float>(GetTime()) * 26.0f) > 0.0f ? WHITE : Color{ 255, 38, 34, 255 });
        if (dm.IsOrbitalDropActive()) edgeBlip(dm.GetOrbitalDropPos(), WHITE);
        for (const auto& orb : dm.GetWreckOrbs()) if (orb.weapon != DmWeaponKind::None) DrawCircleV(toMap(orb.pos.x, orb.pos.z), 2.6f, DmWeaponColor(orb.weapon));
        if (const DmTrafficUnit* carrier = dm.GetCarrier()) edgeBlip(carrier->pos, kDmGold);
        if (dm.IsTankerActive()) edgeBlip(dm.GetTankerPos(), kDmOrange);
        const int mw = dm.GetMostWantedId();
        if (mw >= 0 && mw != p.id && mw < static_cast<int>(dm.GetCars().size()) && dm.GetCars()[static_cast<size_t>(mw)].ghostTimer <= 0.0f) edgeBlip(dm.GetCars()[static_cast<size_t>(mw)].pos, kDmGold);
        DrawTriangle({ cx, cy - 7.0f }, { cx - 5.0f, cy + 5.0f }, { cx + 5.0f, cy + 5.0f }, WHITE);
        EndScissorMode();
        const char* lvl = (arena.LevelAt(p.pos) < 0) ? "TUNNEL" : (arena.LevelAt(p.pos) > 0 ? "PERIPH." : "RUE");
        UiDrawText(lvl, static_cast<int>(x + 8.0f), static_cast<int>(y + 6.0f), 10, kDmCyan);
        if (net) DrawQuickChatFeed(*net, false, y - 8.0f);
    }

    // --- Bottom center: health
    if (p.alive) {
        const float w = std::clamp(m.sw * 0.225f, 220.0f, 460.0f), h = std::max(7.0f, std::round(12.0f * sc));
        const float x = (m.sw - w) * 0.5f, y = m.sh - h - m.pad - 4.0f * sc;
        const float hf = p.GetHpFrac();
        Color hc = DmHpColor(hf);
        if (hf < 0.28f) hc = WithAlpha(hc, 0.65f + 0.35f * std::sin(t * 9.0f));
        DrawRectangleRounded({ x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f }, 0.8f, 6, Color{ 8, 11, 22, 200 });
        if (hf > 0.0f) DrawRectangleRounded({ x, y, std::max(h, w * hf), h }, 0.8f, 6, hc);
        const int fh = std::clamp(static_cast<int>(std::round(20.0f * sc)), 16, 32);
        std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::ceil(p.hp)));
        DrawCrispText(buf, static_cast<int>(x - 12.0f * sc) - UiMeasureText(buf, fh), static_cast<int>(y + (h - static_cast<float>(SnapPixelFont(fh))) * 0.5f), fh, hc, BLACK, 1);
        // Active states & functional damage, in small letters above the bar
        struct Tag { char text[32]; Color color; } tags[6];
        int n = 0; float tw = 0.0f;
        auto tag = [&](const char* txt, Color c) {
            if (n >= 6) return;
            std::snprintf(tags[n].text, sizeof(tags[n].text), "%s", txt); tags[n].color = c;
            tw += static_cast<float>(UiMeasureText(txt, f12)) + (n ? 14.0f * sc : 0.0f); ++n;
        };
        if (p.empTimer > 0.0f)       tag("EMP", kDmCyan);
        if (p.nitroRamTimer > 0.0f)  tag("BELIER", Color{ 72, 150, 255, 255 });
        if (p.invulnTimer > 0.0f)    tag("PROTEGE", kDmCyan);
        if (p.ghostTimer > 0.0f) {
            std::snprintf(buf, sizeof(buf), "FANTOME  %.0f s", std::ceil(p.ghostTimer));
            tag(buf, DmWeaponTint(DmWeaponKind::Ghost));
        }
        if (p.skewered > 0) {
            std::snprintf(buf, sizeof(buf), "BROCHETTE %d  x%.2f", p.skewered, p.GetPointsMult());
            tag(buf, kDmGold);
        }
        if (settings.dmFunctionalDamage && p.visDmgEngine >= kDM.funcEngineThresh) tag("MOTEUR", kUi.danger);
        if (settings.dmFunctionalDamage && p.visDmgRear >= kDM.funcRearThresh)     tag("ESSIEU", kUi.danger);
        float tx = (m.sw - tw) * 0.5f;
        for (int k = 0; k < n; ++k) {
            DrawCrispText(tags[k].text, static_cast<int>(tx), static_cast<int>(y - 6.0f * sc) - SnapPixelFont(f12), f12, tags[k].color, BLACK, 1);
            tx += static_cast<float>(UiMeasureText(tags[k].text, f12)) + 14.0f * sc;
        }
    }

    // --- Blind-spot radar, left of the health bar: only there when somebody is close
    if (p.alive && settings.proximityRadar) {
        const float R  = kRadar.radiusPx * sc;
        const float hw = std::clamp(m.sw * 0.225f, 220.0f, 460.0f) * 0.5f + 40.0f * sc; // Room for the health figure
        const Vector2 c{ m.sw * 0.5f - hw - R - 18.0f * sc, m.sh - m.pad - R };
        const Vector3 f = p.GetForward(), r = p.GetRight();
        bool shown = false;
        for (const auto& o : dm.GetCars()) {
            const float d = Vector3Distance(o.pos, p.pos);
            if (o.id == p.id || !o.alive || o.ghostTimer > 0.0f || d > kRadar.detectRangeM) continue;
            if (!shown) {
                DrawCircleV(c, R, Color{ 6, 9, 18, 170 });
                DrawCircleLinesV(c, R, Color{ kDmCyan.r, kDmCyan.g, kDmCyan.b, 120 });
                DrawRectangleRounded({ c.x - 4.0f * sc, c.y - 7.0f * sc, 8.0f * sc, 14.0f * sc }, 0.4f, 4, WHITE);
                shown = true;
            }
            const Vector3 v = Vector3Subtract(o.pos, p.pos);
            const float deg = std::atan2(v.x * r.x + v.z * r.z, v.x * f.x + v.z * f.z) * RAD2DEG - 90.0f;
            const float k   = std::clamp(1.0f - (d - 4.0f) / (kRadar.detectRangeM - 4.0f), 0.25f, 1.0f);
            DrawRing(c, R * 0.52f, R * 0.96f, deg - 24.0f, deg + 24.0f, 14, WithAlpha(d < kRadar.dangerRangeM ? kUi.danger : kUi.warning, k));
        }
    }

    // --- Bottom right: weapon, speed, nitro. Flares and ability in small letters. The heat of the Gatling is around the reticle
    const float panelW = std::round(236.0f * sc), panelH = std::round(98.0f * sc);
    {
        const float w = panelW, h = panelH, x = m.sw - w - m.pad, y = m.sh - h - m.pad, gx = x + 12.0f * sc, gw = w - 24.0f * sc;
        DrawRectangleRounded({ x, y, w, h }, 0.10f, 5, kHudPlate);
        std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::fabs(SpeedToDisplay(p.forwardSpeed, settings.speedUnit))));
        DrawTextRightFitted(buf, static_cast<int>(x + w - 12.0f * sc), static_cast<int>(y + 9.0f * sc), 110, std::clamp(static_cast<int>(std::round(32.0f * sc)), 20, 44), 20, WHITE, true, 1);

        const Color wc = DmWeaponColor(p.secondaryWeapon);
        const bool  has = (p.secondaryWeapon != DmWeaponKind::None && p.secondaryAmmo > 0);
        DrawTextFitted(has ? DmWeaponShort(p.secondaryWeapon) : "AUCUNE ARME", static_cast<int>(gx), static_cast<int>(y + 11.0f * sc), static_cast<int>(gw * 0.60f), f14, 9, has ? wc : kUi.textMuted, has, 1);
        if (has) for (int i = 0; i < std::min(p.secondaryAmmo, 8); ++i) DrawRectangle(static_cast<int>(gx + static_cast<float>(i) * 10.0f * sc), static_cast<int>(y + 31.0f * sc), static_cast<int>(std::max(4.0f, 6.0f * sc)), static_cast<int>(13.0f * sc), wc);

        const Color nc = p.nitroOn || (dm.GetOverdrive() > 0.0f && std::sin(t * 12.0f) > 0.0f) ? WHITE : Color{ 72, 160, 255, 255 };
        const float ny = y + 54.0f * sc;
        DrawRectangleRounded({ gx, ny, gw, 9.0f * sc }, 0.8f, 5, Color{ 30, 38, 58, 230 });
        if (p.nitro > 0.01f) DrawRectangleRounded({ gx, ny, std::max(9.0f * sc, gw * std::min(1.0f, p.nitro)), 9.0f * sc }, 0.8f, 5, p.nitro > kDM.nitroMinStart ? nc : kUi.textMuted);
        // What has just filled it is written under the gauge, not in the middle of the road
        const float ly = y + 72.0f * sc;
        const bool  drift = p.driftHold > 0.0f && p.driftTime >= kDM.driftDelay, miss = p.nearMissFlash > 0.0f;
        const char* gain = miss || drift ? "NITRO +" : "NITRO";
        const int   fs = std::clamp(static_cast<int>(std::round(11.0f * sc)), 10, 16);
        UiDrawText(gain, static_cast<int>(gx), static_cast<int>(ly), f12, miss || drift ? WHITE : kUi.textMuted);

        // Ability (starts with the nitro as soon as it is ready) and flares: a name when ready, the seconds left otherwise
        const auto& spec = kDM.archetypes[static_cast<int>(p.archetype)];
        const bool  busy = p.bulldozeTimer > 0.0f || p.hookTarget >= 0, able = p.abilityCd <= 0.0f && p.empTimer <= 0.0f;
        float rx = x + w - 12.0f * sc;
        auto small = [&](const char* name, float left, Color ready) {
            if (left > 0.0f) std::snprintf(buf, sizeof(buf), "%s %.0f", name, std::ceil(left));
            else             std::snprintf(buf, sizeof(buf), "%s", name);
            rx -= static_cast<float>(UiMeasureText(buf, fs));
            UiDrawText(buf, static_cast<int>(rx), static_cast<int>(ly + 1.0f), fs, left > 0.0f ? kUi.textMuted : ready);
            rx -= 10.0f * sc;
        };
        small("LEURRES", p.flaresCooldown, kUi.success);
        small(spec.ability, busy ? 0.0f : p.abilityCd, busy ? WHITE : (able ? Color{ 255, 176, 64, 255 } : kUi.textMuted));
    }

    // --- What has just been picked up: right above the weapon panel, clear of the road
    if (const DmPickupToast& pk = dm.GetPickupToast(); pk.timer > 0.0f && p.alive) {
        const float age = kDM.pickupToastSec - pk.timer;
        const float in  = 1.0f - std::pow(1.0f - std::clamp(age / 0.22f, 0.0f, 1.0f), 3.0f);
        const float a   = in * std::clamp(pk.timer / 0.35f, 0.0f, 1.0f);
        const float w = panelW, h = std::round(66.0f * sc);
        const float x = m.sw - w - m.pad + (1.0f - in) * 60.0f * sc, y = m.sh - panelH - m.pad - h - 10.0f * sc;
        const bool  repair = pk.weapon == DmWeaponKind::None;
        const Color c = repair ? kUi.success : DmWeaponColor(pk.weapon);
        DrawRectangleRounded({ x, y, w, h }, 0.16f, 5, WithAlpha(Color{ 8, 10, 22, 236 }, a));
        DrawRectangleRounded({ x, y, w, h }, 0.16f, 5, WithAlpha(Color{ c.r, c.g, c.b, static_cast<unsigned char>(46 + 150.0f * std::clamp(1.0f - age / 0.4f, 0.0f, 1.0f)) }, a));
        DrawRectangleRoundedLinesEx({ x, y, w, h }, 0.16f, 5, 2.0f, WithAlpha(c, a));
        DrawPickupIcon({ x + 33.0f * sc, y + h * 0.5f }, 19.0f * sc, pk.weapon, WithAlpha(c, a));
        const char* title = repair ? (pk.wreck ? "EPAVE RECUPEREE" : "REPARATION") : DmWeaponShort(pk.weapon);
        DrawTextFitted(title, static_cast<int>(x + 64.0f * sc), static_cast<int>(y + 13.0f * sc), static_cast<int>(w - 74.0f * sc),
                       std::clamp(static_cast<int>(std::round(18.0f * sc)), 13, 28), 11, WHITE, true, 1, a);
        if (repair)            std::snprintf(buf, sizeof(buf), "+%.0f PV", pk.healed);
        else if (pk.ammo > 1)  std::snprintf(buf, sizeof(buf), "x%d   %s", pk.ammo, DmWeaponHint(pk.weapon));
        else                   std::snprintf(buf, sizeof(buf), "%s", DmWeaponHint(pk.weapon));
        DrawTextFitted(buf, static_cast<int>(x + 64.0f * sc), static_cast<int>(y + 39.0f * sc), static_cast<int>(w - 74.0f * sc), f14, 9, c, false, 0, a);
    }

    // --- Homing missiles: amber while somebody aims at the player, red and faster and faster once one is on its way
    if (const DeathmatchWorld::MissileThreat th = dm.GetMissileThreat(); th.chased || th.locking) {
        const float near01 = th.chased ? 1.0f - std::clamp(th.eta / 2.6f, 0.0f, 1.0f) : 0.0f;
        const Color c = th.chased ? Color{ 255, 38, 34, 255 } : Color{ 255, 176, 32, 255 };
        // The rhythm accelerates without jumps: the phase is integrated
        threatPhase_ += std::min(GetFrameTime(), 0.05f) * (th.chased ? 2.6f + 5.4f * near01 : 1.2f + 1.0f * th.lockProg);
        threatPhase_ -= std::floor(threatPhase_);
        const float beat = 0.5f + 0.5f * std::cos(threatPhase_ * 2.0f * PI);
        // Where it comes from: a red edge on that side only, and arrows closing in on the centre
        const Vector3 cf = Vector3Normalize(Vector3Subtract(camera.target, camera.position)), cr = Vector3Normalize(Vector3CrossProduct(cf, Vector3{ 0, 1, 0 }));
        const Vector3 dv = Vector3Subtract(th.chased ? th.from : th.lockFrom, p.pos);
        const float   ang = std::atan2(Vector3DotProduct(dv, cr), dv.x * cf.x + dv.z * cf.z);
        const Vector2 mid{ m.sw * 0.5f, m.sh * 0.5f }, dir{ std::sin(ang), -std::cos(ang) }, n{ -dir.y, dir.x };
        if (th.chased) {
            const float depth = (0.10f + 0.07f * near01) * m.sh, al = 0.24f + 0.10f * near01 + 0.26f * beat;
            const int   W = static_cast<int>(m.sw), H = static_cast<int>(m.sh), D = static_cast<int>(depth);
            auto side = [&](float k) { return WithAlpha(c, al * std::clamp((k - 0.25f) / 0.6f, 0.0f, 1.0f)); };
            const Color off = WithAlpha(c, 0.0f);
            if (dir.y < -0.25f) DrawRectangleGradientV(0, 0, W, D, side(-dir.y), off);
            if (dir.y >  0.25f) DrawRectangleGradientV(0, H - D, W, D, off, side(dir.y));
            if (dir.x < -0.25f) DrawRectangleGradientH(0, 0, D, H, side(-dir.x), off);
            if (dir.x >  0.25f) DrawRectangleGradientH(W - D, 0, D, H, off, side(dir.x));
        }
        for (int k = 0; k < (th.chased ? 3 : 1); ++k) {
            const float R = m.sh * 0.34f - static_cast<float>(k) * 20.0f * sc, h = 15.0f * sc, w = (th.chased ? 25.0f - 4.0f * static_cast<float>(k) : 21.0f) * sc;
            const Vector2 tip{ mid.x + dir.x * (R - h), mid.y + dir.y * (R - h) }, a0{ mid.x + dir.x * R - n.x * w, mid.y + dir.y * R - n.y * w }, a1{ mid.x + dir.x * R + n.x * w, mid.y + dir.y * R + n.y * w };
            const float lit = th.chased ? 0.35f + 0.65f * std::max(0.0f, std::cos((threatPhase_ - static_cast<float>(k) * 0.22f) * 2.0f * PI)) : 0.45f + 0.5f * beat;
            DrawLineEx(a0, tip, 9.0f * sc, WithAlpha(BLACK, 0.45f)); DrawLineEx(a1, tip, 9.0f * sc, WithAlpha(BLACK, 0.45f));
            DrawLineEx(a0, tip, 5.5f * sc, WithAlpha(c, lit));       DrawLineEx(a1, tip, 5.5f * sc, WithAlpha(c, lit));
        }
        // The missile itself, when it is on the screen
        Vector2 ms{};
        if (th.chased && ProjectToScreen(th.from, camera, ms)) {
            const float half = std::clamp(560.0f * sc / std::max(6.0f, Vector3Distance(camera.position, th.from)), 16.0f, 46.0f) * (1.0f + 0.15f * beat);
            DrawBracket({ ms.x - half, ms.y - half, half * 2.0f, half * 2.0f }, half * 0.5f, 3.0f, c);
        }
        // Time left, right next to the arrows, and what to press
        const int   fm = std::clamp(static_cast<int>(std::round((th.chased ? 24.0f : 16.0f) * sc)), 14, 40);
        const bool  back = th.chased && p.flaresCooldown <= 0.0f && p.empTimer <= 0.0f && th.eta <= kDM.flaresReturnSec;
        if (th.chased && th.count > 1) std::snprintf(buf, sizeof(buf), "%d MISSILES  %.1f s", th.count, th.eta);
        else if (th.chased)            std::snprintf(buf, sizeof(buf), "MISSILE  %.1f s", th.eta);
        else                           std::snprintf(buf, sizeof(buf), "%s", th.lockProg >= 0.99f ? "VERROUILLE" : "ON VOUS VISE");
        const float R = m.sh * 0.34f - 24.0f * sc, tw = static_cast<float>(UiMeasureText(buf, fm)), away = dir.x > 0.35f ? -1.0f : 1.0f; // Always towards the middle of the screen
        const float tx = mid.x + dir.x * R + away * (44.0f * sc + tw * 0.5f), ty = mid.y + dir.y * R - 10.0f * sc;
        DrawCenteredCrisp(buf, tx, ty, fm, back ? Color{ 90, 255, 160, 255 } : c, 1.0f, 2);
        if (th.chased && p.flaresCooldown <= 0.0f) {
            std::snprintf(buf, sizeof(buf), "%s : %s", ActionLabel(settings, GameAction::Flares, gamepad).c_str(), back ? "RENVOYER !" : "LEURRES");
            DrawCenteredCrisp(buf, tx, ty + 30.0f * sc, f14, back ? Color{ 90, 255, 160, 255 } : WHITE, 1.0f, 1);
        }
    } else threatPhase_ = 0.0f;

    // --- A bomb on the roof, a red circle, or a falling building: only the most pressing one
    const float warnBeat = 0.65f + 0.35f * std::sin(static_cast<float>(GetTime()) * 14.0f);
    const int   warnFont = std::clamp(static_cast<int>(std::round(28.0f * sc)), 24, 42);
    const bool  inStrike = p.alive && !dm.IsMatchOver() && dm.InStrikeZone(arena, p.pos, 1.0f);
    const DeathmatchWorld::MortarThreat shell = dm.IsMatchOver() ? DeathmatchWorld::MortarThreat{} : dm.GetMortarThreat(p.id);
    if (shell.count > 0) {
        if (shell.count > 1) std::snprintf(buf, sizeof(buf), "%d OBUS SUR TOI  %.1f s", shell.count, shell.eta);
        else                 std::snprintf(buf, sizeof(buf), "OBUS SUR TOI  %.1f s", shell.eta);
        DrawCenteredCrisp(buf, m.sw * 0.5f, m.sh * 0.60f, warnFont, kUi.danger, 0.55f + 0.45f * warnBeat, 2);
        if (shell.chased && p.flaresCooldown <= 0.0f && p.empTimer <= 0.0f) std::snprintf(buf, sizeof(buf), "%s : LEURRES", ActionLabel(settings, GameAction::Flares, gamepad).c_str());
        else std::snprintf(buf, sizeof(buf), "%s", shell.frozen ? "SORS DU CERCLE !" : "PREPARE-TOI A FREINER OU TOURNER");
        DrawCenteredCrisp(buf, m.sw * 0.5f, m.sh * 0.60f + static_cast<float>(warnFont) + 8.0f * sc, f14, WHITE, 1.0f, 1);
    }
    else if (inStrike) DrawCenteredCrisp("SORS DE LA ZONE !", m.sw * 0.5f, m.sh * 0.60f, warnFont, kUi.danger, warnBeat, 2);
    else if (p.alive && !dm.IsMatchOver() && p.potatoTimer > 0.0f) {
        std::snprintf(buf, sizeof(buf), "BOMBE  %.1f s", p.potatoTimer);
        DrawCenteredCrisp(buf, m.sw * 0.5f, m.sh * 0.60f, warnFont, Color{ 255, 196, 72, 255 }, 0.55f + 0.45f * warnBeat, 2);
        DrawCenteredCrisp("TOUCHE UNE AUTRE VOITURE", m.sw * 0.5f, m.sh * 0.60f + static_cast<float>(warnFont) + 8.0f * sc, f14, WHITE, 1.0f, 1);
    }
    else if (p.alive && !dm.IsMatchOver()) for (const auto& b : arena.GetBuildings()) {
        if (b.FallWarning() <= 0.0f || !b.InFallZone(p.pos.x, p.pos.z, 1.5f) || std::fabs(arena.RelativeY(p.pos)) > 4.5f) continue;
        DrawCenteredCrisp("SORS DE LA ZONE DE CHUTE !", m.sw * 0.5f, m.sh * 0.60f, warnFont, kUi.danger, warnBeat, 2);
        break;
    }

    // --- First start: 3, 2, 1, GO
    if (dm.GetCountdown() > 0.0f || dm.GetGoTimer() > 0.0f) {
        const float cy = m.sh * 0.30f;
        if (dm.IsWaitingForPilots()) DrawCenteredCrisp("EN ATTENTE DES AUTRES PILOTES", m.sw * 0.5f, cy, std::clamp(static_cast<int>(std::round(26.0f * sc)), 22, 40), WHITE, 1.0f, 2);
        else {
            const bool  go = dm.GetCountdown() <= 0.0f;
            const float in = go ? 1.0f - dm.GetGoTimer() : 1.0f - (dm.GetCountdown() - std::floor(std::max(0.0f, dm.GetCountdown() - 0.0001f))); // 0..1 in the current second
            const float pop = 1.0f + 0.55f * std::pow(1.0f - std::clamp(in * 4.0f, 0.0f, 1.0f), 2.0f);
            if (go) std::snprintf(buf, sizeof(buf), "GO !");
            else    std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::ceil(dm.GetCountdown())));
            const int fs = std::clamp(static_cast<int>(std::round(110.0f * sc * pop)), 60, 260);
            DrawCenteredCrisp(buf, m.sw * 0.5f, cy - static_cast<float>(fs) * 0.5f, fs, go ? Color{ 90, 255, 140, 255 } : Color{ 255, 214, 52, 255 }, std::clamp((1.0f - in) * 3.0f, 0.0f, 1.0f), 4);
        }
    }

    // --- Announcer
    if (dm.GetAnnouncerTimer() > 0.0f && !dm.GetAnnouncerText().empty() && !dm.IsMatchOver()) {
        const float a = std::clamp(dm.GetAnnouncerTimer() / 0.35f, 0.0f, 1.0f);
        DrawCenteredCrisp(dm.GetAnnouncerText().c_str(), m.sw * 0.5f, announceY, std::clamp(static_cast<int>(std::round(28.0f * sc)), 22, 44), dm.GetAnnouncerColor(), a, 2);
        DrawCenteredCrisp(dm.GetAnnouncerSub().c_str(), m.sw * 0.5f, announceY + 35.0f * sc, f14, WHITE, a, 1);
    }

    // --- End of the match: said in full, with the reason and the result, before the scores
    if (dm.IsMatchOver()) {
        const float e = dm.GetEndTime(), in = 1.0f - std::pow(1.0f - std::clamp(e / 0.45f, 0.0f, 1.0f), 3.0f), late = std::clamp((e - 0.35f) / 0.35f, 0.0f, 1.0f);
        const auto  st = DmStandings(dm);
        const bool  won = p.rank == 1;
        const Color ac = won ? kDmGold : kDmPink;
        const float h = 190.0f * sc, y = m.sh * 0.40f - h * 0.5f;
        DrawRectangle(0, static_cast<int>(y), static_cast<int>(m.sw), static_cast<int>(h), Color{ 5, 6, 14, static_cast<unsigned char>(190.0f * in) });
        const float line = m.sw * in;
        DrawRectangleRec({ (m.sw - line) * 0.5f, y, line, 3.0f * sc }, ac);
        DrawRectangleRec({ (m.sw - line) * 0.5f, y + h - 3.0f * sc, line, 3.0f * sc }, ac);
        DrawCenteredCrisp("PARTIE TERMINEE", m.sw * 0.5f, y + 22.0f * sc, std::clamp(static_cast<int>(std::round(62.0f * sc)), 36, 80), WHITE, in, 3);
        const char* why = dm.IsOvertime() ? "Mort subite terminee" : (dm.GetFormat() != DmWinFormat::TimeOnly && !st.empty() && dm.GetTimeRemaining() > 0.0f ? "Limite de kills atteinte" : "Temps ecoule");
        if (dm.GetFormat() == DmWinFormat::KillsOnly && !dm.IsOvertime()) why = "Limite de kills atteinte";
        DrawCenteredCrisp(why, m.sw * 0.5f, y + 96.0f * sc, f14, kUi.textSecondary, late, 1);
        if (won) std::snprintf(buf, sizeof(buf), "VICTOIRE !");
        else     std::snprintf(buf, sizeof(buf), "%s GAGNE, VOUS FINISSEZ %de", st.empty() ? "" : st.front()->driverName.c_str(), p.rank);
        DrawCenteredCrisp(buf, m.sw * 0.5f, y + 126.0f * sc, std::clamp(static_cast<int>(std::round(30.0f * sc)), 20, 44), ac, late, 2);
    }

    // --- Death: killcam banner and respawn countdown
    if (!p.alive && !dm.IsMatchOver()) {
        const int bandH = static_cast<int>(std::round(m.sh * 0.085f));
        DrawRectangle(0, 0, static_cast<int>(m.sw), bandH / 2, Color{ 0, 0, 0, 150 });
        const float y = m.sh * 0.70f;
        const int kid = dm.GetKillcamKillerId();
        if (kid >= 0 && kid < static_cast<int>(dm.GetCars().size()) && kid != p.id) {
            std::snprintf(buf, sizeof(buf), "ELIMINE PAR %s", dm.GetCars()[static_cast<size_t>(kid)].driverName.c_str());
        } else {
            std::snprintf(buf, sizeof(buf), "VEHICULE DETRUIT");
        }
        DrawCenteredCrisp(buf, m.sw * 0.5f, y, 30, kUi.danger, 1.0f, 2);
        if (!dm.GetKillcamWeapon().empty()) DrawCenteredCrisp(dm.GetKillcamWeapon().c_str(), m.sw * 0.5f, y + 36.0f, f14, kDmOrange, 1.0f, 1);
        if (p.eliminatedOT) std::snprintf(buf, sizeof(buf), "ELIMINE EN MORT SUBITE");
        else                std::snprintf(buf, sizeof(buf), "RETOUR AU COMBAT DANS %.0f", std::ceil(std::max(0.0f, p.respawnTimer)));
        DrawCenteredCrisp(buf, m.sw * 0.5f, y + 58.0f, f14, WHITE, 1.0f, 1);
    }
    if (settings.showFps) toastAnchorY_ = DrawFpsCounter(settings, toastAnchorY_) + 4.0f;
}

// ============================================================================
// Results
// ============================================================================

MenuAction HudAndMenus::UpdateDeathmatchResults(const ControlInput& input, bool& outClickSfx, bool isMultiplayer, bool isHost) {
    outClickSfx = false;
    constexpr int buttons = 2;
    if (input.menuUp || input.menuDown || input.menuLeft || input.menuRight) {
        resultsIdx_ = (resultsIdx_ + (input.menuDown || input.menuRight ? 1 : buttons - 1)) % buttons;
        outClickSfx = true;
    }
    bool confirm = input.menuConfirm;
    const DmResultsLayout R = ComputeDmResultsLayout(buttons);
    for (int i = 0; i < buttons; ++i) {
        if (!CheckCollisionPointRec(GetMousePosition(), R.btn[i])) continue;
        if (Vector2LengthSqr(GetMouseDelta()) > 0.25f) resultsIdx_ = i;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { resultsIdx_ = i; confirm = true; }
    }
    if (input.menuBack) return isMultiplayer ? MenuAction::MpLeaveLobby : MenuAction::ReturnToMenu;
    if (!confirm || overlayFade_ < 0.9f) return MenuAction::None; // Ignore a trigger still held from the fight

    if (isMultiplayer) {
        if (resultsIdx_ != 0) return MenuAction::MpLeaveLobby;
        return isHost ? MenuAction::MpReturnToLobby : MenuAction::None;
    }
    return (resultsIdx_ == 0) ? MenuAction::RestartRace : MenuAction::ReturnToMenu;
}

void HudAndMenus::DrawDeathmatchResults(const DeathmatchWorld& dm, const PlayerProfile& profile, bool isHost) const {
    if (dm.GetCars().empty()) return;
    constexpr int buttons = 2;
    const DmResultsLayout R = ComputeDmResultsLayout(buttons);
    const float sc = R.m.scale;
    const float fade = overlayFade_;
    const DmCar& p = dm.GetPlayer();
    const auto st = DmStandings(dm);
    char buf[96];

    DrawRectangle(0, 0, static_cast<int>(R.m.sw), static_cast<int>(R.m.sh), WithAlpha(kUi.bgBackdrop, fade));
    const Color ac = (p.rank == 1) ? kDmGold : kDmPink;
    DrawGlassCard({ R.bx, R.by, R.bw, R.bh }, 0.04f, kUi.bgDeep, Color{ ac.r, ac.g, ac.b, 195 }, ac, true, fade, true);
    if (p.rank == 1) std::snprintf(buf, sizeof(buf), "VICTOIRE !");
    else             std::snprintf(buf, sizeof(buf), "%s GAGNE LE COMBAT", st.front()->driverName.c_str());
    DrawTextFitted(buf, static_cast<int>(R.bx + 26.0f), static_cast<int>(R.by + 16.0f * sc), static_cast<int>(R.bw * 0.60f),
                   std::clamp(static_cast<int>(std::round(28.0f * sc)), 20, 40), 16, ac, true, 2, fade);
    std::snprintf(buf, sizeof(buf), "+%d XP   |   NIVEAU %d", profile.lastXpEarned, GetDriverLevel(profile.xp));
    DrawTextRightFitted(buf, static_cast<int>(R.bx + R.bw - 26.0f), static_cast<int>(R.by + 22.0f * sc), static_cast<int>(R.bw * 0.34f),
                        std::clamp(static_cast<int>(std::round(15.0f * sc)), 12, 20), 10, profile.lastLevelUp ? kDmGold : kUi.success, true, 1, fade);

    if (profile.lastUnlocks != 0) {
        std::string won = "DEBLOQUE : ";
        bool first = true;
        for (int i = 0; i < GetPerkTableSize(); ++i) if ((profile.lastUnlocks >> i) & 1u) { won += (first ? "" : ", ") + GetPerkTableName(i); first = false; }
        DrawTextRightFitted(won.c_str(), static_cast<int>(R.bx + R.bw - 26.0f), static_cast<int>(R.by + 44.0f * sc), static_cast<int>(R.bw * 0.60f),
                            std::clamp(static_cast<int>(std::round(13.0f * sc)), 11, 18), 9, kDmGold, true, 1, fade);
    }

    // Table
    const float tx = R.bx + 24.0f, tw = R.bw * 0.60f;
    const float ty = R.by + 62.0f * sc;
    const float tb = R.btn[0].y - 12.0f;
    const float rh = std::clamp((tb - ty) / static_cast<float>(st.size() + 1), 17.0f, 36.0f);
    const int   rf = std::clamp(static_cast<int>(rh * 0.55f), 10, 16);
    const float cK = tx + tw * 0.66f, cD = tx + tw * 0.76f, cA = tx + tw * 0.86f, cS = tx + tw - 10.0f;
    DrawTextFitted("PILOTE", static_cast<int>(tx + 34.0f), static_cast<int>(ty + 4.0f), 120, 10, 10, kUi.textMuted, false, 0, fade);
    DrawTextRightFitted("K", static_cast<int>(cK), static_cast<int>(ty + 4.0f), 40, 10, 10, kUi.textMuted, false, 0, fade);
    DrawTextRightFitted("M", static_cast<int>(cD), static_cast<int>(ty + 4.0f), 40, 10, 10, kUi.textMuted, false, 0, fade);
    DrawTextRightFitted("A", static_cast<int>(cA), static_cast<int>(ty + 4.0f), 40, 10, 10, kUi.textMuted, false, 0, fade);
    DrawTextRightFitted("SCORE", static_cast<int>(cS), static_cast<int>(ty + 4.0f), 60, 10, 10, kUi.textMuted, false, 0, fade);
    for (size_t i = 0; i < st.size(); ++i) {
        const DmCar& c = *st[i];
        const bool me = (c.id == p.id);
        Rectangle r{ tx, ty + rh * static_cast<float>(i + 1), tw, rh - 3.0f };
        DrawRectangleRounded(r, 0.22f, 4, WithAlpha(me ? Color{ kDmPink.r, kDmPink.g, kDmPink.b, 70 } : kUi.bgRow, fade));
        const int y = static_cast<int>(r.y + (r.height - static_cast<float>(SnapPixelFont(rf))) * 0.5f);
        Color tc = me ? WHITE : kUi.textPrimary;
        Color rk = (c.rank == 1) ? kDmGold : (c.rank == 2 ? Color{ 214, 224, 240, 255 } : (c.rank == 3 ? Color{ 228, 148, 76, 255 } : kUi.textMuted));
        std::snprintf(buf, sizeof(buf), "%d", c.rank);
        DrawTextFitted(buf, static_cast<int>(tx + 10.0f), y, 22, rf, 10, rk, true, 1, fade);
        DrawTextFitted(c.driverName.c_str(), static_cast<int>(tx + 34.0f), y, static_cast<int>(tw * 0.27f), rf, 9, tc, me, 1, fade);
        DrawTextFitted(DmArchetypeLabel(c.archetype), static_cast<int>(tx + tw * 0.38f), y, static_cast<int>(tw * 0.21f), 10, 9, kUi.textMuted, false, 0, fade);
        const int vals[4] = { c.kills, c.deaths, c.assists, c.score };
        const float cols[4] = { cK, cD, cA, cS };
        for (int k = 0; k < 4; ++k) {
            std::snprintf(buf, sizeof(buf), "%d", vals[k]);
            DrawTextRightFitted(buf, static_cast<int>(cols[k]), y, 60, rf, 9, k == 3 ? kDmGold : tc, false, 0, fade);
        }
    }

    // Awards
    const float ax = tx + tw + 14.0f, aw = R.bx + R.bw - 24.0f - ax;
    DrawSectionHeader(ax, ty + 2.0f, aw, "DISTINCTIONS", kDmGold, sc, fade);
    const auto& awards = dm.GetAwards();
    const float ah = std::clamp((tb - ty - 24.0f) / std::max(1.0f, static_cast<float>(awards.size())), 34.0f, 58.0f);
    for (size_t i = 0; i < awards.size(); ++i) {
        const auto& a = awards[i];
        Rectangle r{ ax, ty + 24.0f + ah * static_cast<float>(i), aw, ah - 5.0f };
        DrawRectangleRounded(r, 0.16f, 4, WithAlpha(a.playerWon ? Color{ kDmGold.r, kDmGold.g, kDmGold.b, 48 } : kUi.bgRow, fade));
        if (a.playerWon) DrawRectangleRoundedLinesEx(r, 0.16f, 4, 1.2f, WithAlpha(kDmGold, fade));
        DrawTextFitted(a.title, static_cast<int>(r.x + 10.0f), static_cast<int>(r.y + 5.0f), static_cast<int>(aw * 0.68f), 12, 9, a.playerWon ? kDmGold : kDmCyan, true, 1, fade);
        std::snprintf(buf, sizeof(buf), "%s (%d)", a.winnerName.c_str(), a.statValue);
        DrawTextFitted(buf, static_cast<int>(r.x + 10.0f), static_cast<int>(r.y + r.height * 0.52f), static_cast<int>(aw - 20.0f), 12, 9, WHITE, false, 0, fade);
        if (a.playerWon) {
            std::snprintf(buf, sizeof(buf), "+%d XP", kDM.awardXpBonus);
            DrawTextRightFitted(buf, static_cast<int>(r.x + r.width - 8.0f), static_cast<int>(r.y + 5.0f), 70, 12, 9, kUi.success, false, 0, fade);
        }
    }
    if (awards.empty()) DrawTextFitted("Aucune distinction cette fois.", static_cast<int>(ax), static_cast<int>(ty + 28.0f), static_cast<int>(aw), 12, 9, kUi.textMuted, false, 0, fade);

    const bool mp = dm.IsMultiplayer();
    const char* l0 = mp ? (isHost ? "RETOUR AU SALON" : "EN ATTENTE DE L'HOTE") : "REVANCHE";
    const char* l1 = mp ? "QUITTER" : "MENU PRINCIPAL";

    for (int i = 0; i < buttons; ++i) {
        const bool sel = (i == resultsIdx_);
        Color bc = (i == 0) ? ((mp && !isHost) ? kUi.textMuted : kDmPink) : kUi.info;
        DrawRectangleRounded(R.btn[i], 0.22f, 5, WithAlpha(Color{ bc.r, bc.g, bc.b, static_cast<unsigned char>(sel ? 190 : 60) }, fade));
        DrawRectangleRoundedLinesEx(R.btn[i], 0.22f, 5, sel ? 1.8f : 1.1f, WithAlpha(sel ? WHITE : bc, fade));
        DrawCenteredCrisp(i == 0 ? l0 : l1, R.btn[i].x + R.btn[i].width * 0.5f, R.btn[i].y + (R.btn[i].height - 16.0f) * 0.5f, 16, WHITE, fade, 1);
    }
}

} // namespace game
