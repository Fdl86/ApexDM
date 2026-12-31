#include "hud.h"
#include "benchmark.h"
#include "update.h"
#include "music.h"
#include "vehicles.h"
#include "car_look.h"
#include "raymath.h"
#include "loading.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace game {

namespace {

// UI design system: palette, crisp pixel font, glass cards, sliders, toggles (100% procedural)

struct UiPalette {
    // Smoked glass surfaces
    Color bgDeep      = {   8,  12,  20, 232 };
    Color bgPanel     = {  11,  17,  29, 212 };
    Color bgCard      = {  15,  22,  36, 204 };
    Color bgSubCard   = {  19,  28,  46, 210 };
    Color bgRow       = {  15,  23,  38, 158 };
    Color bgRowHover  = {  28,  44,  72, 214 };
    Color bgBackdrop  = {   5,   9,  16, 168 };

    // Edges, highlights & shadows
    Color borderSubtle = { 126, 162, 206,  86 };
    Color borderBright = { 164, 204, 248, 175 };
    Color topSheen     = { 255, 255, 255,  22 };
    Color shadow       = {   2,   4,   8, 118 };

    // Typography hierarchy
    Color textPrimary   = { 245, 249, 255, 255 };
    Color textSecondary = { 184, 204, 230, 240 };
    Color textMuted     = { 130, 152, 182, 218 };

    // Semantic state colors
    Color danger   = { 248,  64,  64, 255 };
    Color warning  = { 255, 198,  46, 255 };
    Color success  = {  72, 242, 142, 255 };
    Color info     = {  82, 226, 255, 255 };

    // Semantic mode accents
    // Accents
    Color gold     = { 255, 208,  48, 255 };
    Color crimson  = { 234,  44,  54, 255 };
    Color magenta  = { 248,  72, 202, 255 };
    Color blue = {  52, 162, 255, 255 };
    Color emerald  = {  52, 232, 162, 255 };
};

constexpr UiPalette kUi{};

struct UiMetrics {
    float sw;
    float sh;
    float scale;
    float pad;
};

UiMetrics ComputeUiMetrics() {
    UiMetrics m{};
    m.sw    = static_cast<float>(std::max(320, GetScreenWidth()));
    m.sh    = static_cast<float>(std::max(240, GetScreenHeight()));
    m.scale = std::clamp(std::min(m.sw / 1280.0f, m.sh / 720.0f), 0.78f, 1.52f);
    m.pad   = std::round(14.0f * m.scale);
    return m;
}

inline Color WithAlpha(Color c, float alpha) {
    float a = std::clamp(alpha, 0.0f, 1.0f);
    return Color{ c.r, c.g, c.b, static_cast<unsigned char>(static_cast<float>(c.a) * a) };
}

// ============================================================================
// Pixel-Perfect Raylib Default Font (exact integer multiples 10/20/30/40/50px)
// Preserves the authentic Neo-Retro Arcade identity with zero blurry/jagged scaling
// ============================================================================

inline int SnapPixelFont(int size) {
    if (size >= 25) return std::clamp(((size + 5) / 10) * 10, 30, 80);
    if (size >= 17) return 20;
    if (size >= 15) return 16;
    if (size >= 13) return 14;
    if (size >= 11) return 12;
    return 10;
}

inline float UiFontSpacing(int fontSize) {
    return std::max(1.0f, std::floor(static_cast<float>(fontSize) * 0.10f));
}

inline int UiMeasureText(const char* text, int fontSize) {
    if (!text || text[0] == '\0') return 0;
    int snapped = SnapPixelFont(fontSize);
    Vector2 sz = MeasureTextEx(GetFontDefault(), text, static_cast<float>(snapped), UiFontSpacing(snapped));
    return static_cast<int>(std::ceil(sz.x));
}

inline void UiDrawText(const char* text, int x, int y, int fontSize, Color col) {
    if (!text || text[0] == '\0') return;
    int snapped = SnapPixelFont(fontSize);
    DrawTextEx(GetFontDefault(), text, Vector2{ static_cast<float>(x), static_cast<float>(y) },
               static_cast<float>(snapped), UiFontSpacing(snapped), col);
}

// Fast perimeter-ring arcade outlined text (crisp retro readability)
void DrawCrispText(const char* text, int x, int y, int fontSize,
                   Color fill, Color outline, int thickness = 1) {
    if (!text || text[0] == '\0') return;
    int snapped = SnapPixelFont(fontSize);
    if (thickness <= 0) {
        UiDrawText(text, x, y, snapped, fill);
        return;
    }
    if (thickness == 1) {
        UiDrawText(text, x - 1, y,     snapped, outline);
        UiDrawText(text, x + 1, y,     snapped, outline);
        UiDrawText(text, x,     y - 1, snapped, outline);
        UiDrawText(text, x,     y + 1, snapped, outline);
    } else {
        const int t = std::min(thickness, 3);
        const int d = std::max(1, (t * 7 + 5) / 10);
        UiDrawText(text, x - t, y,     snapped, outline);
        UiDrawText(text, x + t, y,     snapped, outline);
        UiDrawText(text, x,     y - t, snapped, outline);
        UiDrawText(text, x,     y + t, snapped, outline);
        UiDrawText(text, x - d, y - d, snapped, outline);
        UiDrawText(text, x + d, y - d, snapped, outline);
        UiDrawText(text, x - d, y + d, snapped, outline);
        UiDrawText(text, x + d, y + d, snapped, outline);
    }
    UiDrawText(text, x, y, snapped, fill);
}

int FitFontSize(const char* text, int maxW, int maxFont, int minFont) {
    static constexpr int kSizes[] = { 80, 70, 60, 50, 40, 30, 20, 16, 14, 12, 10 };
    int startF = SnapPixelFont(maxFont);
    int minSnap = SnapPixelFont(minFont);
    if (!text || maxW <= 8) return minSnap;
    for (int f : kSizes) {
        if (f > startF) continue;
        if (f <= minSnap) return minSnap;
        if (UiMeasureText(text, f) <= maxW) return f;
    }
    return minSnap;
}

void DrawTextFitted(const char* text, int x, int y, int maxW, int maxFont, int minFont,
                    Color fill, bool outlined = false, int thickness = 1, float alpha = 1.0f) {
    int f = FitFontSize(text, maxW, maxFont, minFont);
    Color c = WithAlpha(fill, alpha);
    if (outlined) {
        DrawCrispText(text, x, y, f, c, Color{ 0, 0, 0, static_cast<unsigned char>(215.0f * std::clamp(alpha, 0.0f, 1.0f)) }, thickness);
    } else {
        UiDrawText(text, x, y, f, c);
    }
}

void DrawTextRightFitted(const char* text, int rightX, int y, int maxW, int maxFont, int minFont,
                         Color fill, bool outlined = false, int thickness = 1, float alpha = 1.0f) {
    int f = FitFontSize(text, maxW, maxFont, minFont);
    int w = UiMeasureText(text, f);
    Color c = WithAlpha(fill, alpha);
    if (outlined) {
        DrawCrispText(text, rightX - w, y, f, c, Color{ 0, 0, 0, static_cast<unsigned char>(215.0f * std::clamp(alpha, 0.0f, 1.0f)) }, thickness);
    } else {
        UiDrawText(text, rightX - w, y, f, c);
    }
}

void DrawGlassCard(Rectangle r, float roundness, Color bg, Color border,
                   Color accentBar = Color{ 0, 0, 0, 0 }, bool accentOnTop = false,
                   float alpha = 1.0f, bool shadow = true) {
    if (r.width <= 2.0f || r.height <= 2.0f) return;
    if (shadow) {
        Rectangle shR{ r.x + 2.0f, r.y + 4.0f, r.width, r.height };
        DrawRectangleRounded(shR, roundness, 6, WithAlpha(kUi.shadow, alpha));
    }
    DrawRectangleRounded(r, roundness, 6, WithAlpha(bg, alpha));

    // Subtle smoked-glass top reflection sheen
    float sheenH = std::clamp(r.height * 0.24f, 6.0f, 22.0f);
    DrawRectangleGradientV(static_cast<int>(r.x + 3.0f), static_cast<int>(r.y + 2.0f),
                           static_cast<int>(std::max(1.0f, r.width - 6.0f)),
                           static_cast<int>(sheenH),
                           WithAlpha(kUi.topSheen, alpha), Color{ 255, 255, 255, 0 });

    if (border.a > 0) {
        DrawRectangleRoundedLinesEx(r, roundness, 6, 1.3f, WithAlpha(border, alpha));
    }
    if (accentBar.a > 0) {
        if (accentOnTop) {
            DrawRectangleRounded({ r.x + 2.0f, r.y, r.width - 4.0f, 3.0f }, 0.5f, 4, WithAlpha(accentBar, alpha));
        } else {
            DrawRectangleRounded({ r.x, r.y + 3.0f, 3.5f, std::max(4.0f, r.height - 6.0f) }, 0.5f, 4, WithAlpha(accentBar, alpha));
        }
    }
}

void DrawSectionHeader(float x, float y, float w, const char* title, Color accent, float scale, float alpha = 1.0f) {
    int f = std::clamp(static_cast<int>(std::round(12.0f * scale)), 11, 15);
    float barH = std::max(10.0f, static_cast<float>(f) - 1.0f);
    DrawRectangleRounded({ x, y + 1.0f, 3.5f, barH }, 0.5f, 4, WithAlpha(accent, alpha));
    DrawCrispText(title, static_cast<int>(x + 9.0f), static_cast<int>(y), f, WithAlpha(accent, alpha),
                  Color{ 0, 0, 0, static_cast<unsigned char>(190.0f * alpha) }, 1);
    int tw = UiMeasureText(title, f);
    float lineX = x + 16.0f + static_cast<float>(tw);
    if (lineX + 12.0f < x + w) {
        DrawLineEx({ lineX, y + barH * 0.55f + 1.0f }, { x + w, y + barH * 0.55f + 1.0f },
                   1.0f, WithAlpha(Color{ accent.r, accent.g, accent.b, 85 }, alpha));
    }
}

void DrawPillBadge(Rectangle r, const char* txt, int fontSize, Color bg, Color border, Color txtCol, float alpha = 1.0f) {
    DrawRectangleRounded(r, 0.48f, 6, WithAlpha(bg, alpha));
    if (border.a > 0) {
        DrawRectangleRoundedLinesEx(r, 0.48f, 6, 1.1f, WithAlpha(border, alpha));
    }
    int f = FitFontSize(txt, static_cast<int>(r.width - 10.0f), fontSize, 9);
    int tw = UiMeasureText(txt, f);
    UiDrawText(txt,
             static_cast<int>(r.x + (r.width - static_cast<float>(tw)) * 0.5f),
             static_cast<int>(r.y + (r.height - static_cast<float>(f)) * 0.5f),
             f, WithAlpha(txtCol, alpha));
}

void DrawToggleSwitch(Rectangle r, bool on, Color accent, bool hovered, float alpha = 1.0f) {
    Color trackBg = on
        ? Color{ static_cast<unsigned char>(accent.r * 0.35f), static_cast<unsigned char>(accent.g * 0.35f), static_cast<unsigned char>(accent.b * 0.35f), 235 }
        : Color{ 28, 36, 52, 235 };
    Color trackBd = on ? accent : (hovered ? kUi.borderBright : kUi.borderSubtle);
    DrawRectangleRounded(r, 0.5f, 8, WithAlpha(trackBg, alpha));
    DrawRectangleRoundedLinesEx(r, 0.5f, 8, hovered ? 1.6f : 1.2f, WithAlpha(trackBd, alpha));

    const float pad = 2.5f;
    const float knobD = std::max(10.0f, r.height - pad * 2.0f);
    const float knobX = on ? (r.x + r.width - pad - knobD) : (r.x + pad);
    const float knobY = r.y + pad;

    const char* lbl = on ? "ON" : "OFF";
    int lf = std::clamp(static_cast<int>(r.height * 0.52f), 9, 12);
    int lw = UiMeasureText(lbl, lf);
    float lblX = on ? (r.x + 7.0f) : (r.x + r.width - static_cast<float>(lw) - 6.0f);
    UiDrawText(lbl, static_cast<int>(lblX), static_cast<int>(r.y + (r.height - static_cast<float>(lf)) * 0.5f),
             lf, WithAlpha(on ? WHITE : kUi.textMuted, alpha));

    DrawCircle(static_cast<int>(knobX + knobD * 0.5f), static_cast<int>(knobY + knobD * 0.5f),
               knobD * 0.5f, WithAlpha(on ? WHITE : Color{ 162, 178, 202, 255 }, alpha));
}

void DrawSliderControl(Rectangle trackR, float frac, Color accent, bool active, bool hovered,
                       const char* valTxt, float scale, float alpha = 1.0f) {
    frac = std::clamp(frac, 0.0f, 1.0f);
    const float barH = std::max(5.0f, std::round(6.0f * scale));
    const float cy   = trackR.y + trackR.height * 0.5f;
    Rectangle barBg{ trackR.x, cy - barH * 0.5f, trackR.width, barH };
    DrawRectangleRounded(barBg, 0.5f, 4, WithAlpha(Color{ 26, 36, 56, 235 }, alpha));

    if (frac > 0.005f) {
        Rectangle fillR{ barBg.x, barBg.y, std::max(barH, barBg.width * frac), barH };
        DrawRectangleRounded(fillR, 0.5f, 4, WithAlpha(accent, alpha));
    }
    DrawRectangleRoundedLinesEx(barBg, 0.5f, 4, 1.0f, WithAlpha(Color{ 140, 175, 215, 110 }, alpha));

    float knobX = barBg.x + barBg.width * frac;
    float knobR = (active || hovered) ? std::round(7.0f * scale) : std::round(5.5f * scale);
    DrawCircle(static_cast<int>(knobX), static_cast<int>(cy), knobR + 1.5f, WithAlpha(Color{ 8, 12, 22, 220 }, alpha));
    DrawCircle(static_cast<int>(knobX), static_cast<int>(cy), knobR,
               WithAlpha((active || hovered) ? WHITE : Color{ 226, 238, 252, 245 }, alpha));
    if (active || hovered) {
        DrawCircleLines(static_cast<int>(knobX), static_cast<int>(cy), knobR + 2.0f, WithAlpha(accent, alpha));
    }

    if (valTxt && valTxt[0] != '\0') {
        int vf = std::clamp(static_cast<int>(std::round(13.0f * scale)), 11, 16);
        int vw = UiMeasureText(valTxt, vf);
        UiDrawText(valTxt, static_cast<int>(trackR.x - static_cast<float>(vw) - 10.0f),
                 static_cast<int>(cy - static_cast<float>(vf) * 0.5f),
                 vf, WithAlpha(active ? WHITE : kUi.textPrimary, alpha));
    }
}

void DrawSegmentedStatBar(Rectangle r, float frac, int segments, Color col, float alpha = 1.0f) {
    frac = std::clamp(frac, 0.0f, 1.0f);
    segments = std::max(4, segments);
    const float gap = 2.5f;
    const float segW = (r.width - gap * static_cast<float>(segments - 1)) / static_cast<float>(segments);
    const float filledF = frac * static_cast<float>(segments);
    for (int i = 0; i < segments; ++i) {
        float sx = r.x + static_cast<float>(i) * (segW + gap);
        Rectangle sr{ sx, r.y, segW, r.height };
        float segFill = std::clamp(filledF - static_cast<float>(i), 0.0f, 1.0f);
        DrawRectangleRounded(sr, 0.35f, 3, WithAlpha(Color{ 26, 36, 56, 225 }, alpha));
        if (segFill > 0.04f) {
            Rectangle fr{ sx, r.y, std::max(2.0f, segW * segFill), r.height };
            DrawRectangleRounded(fr, 0.35f, 3, WithAlpha(col, alpha));
        }
    }
}

void DrawArrowPair(Rectangle leftR, Rectangle rightR, bool rowSel, Vector2 mouse, Color accent, float alpha = 1.0f) {
    for (int side = 0; side < 2; ++side) {
        Rectangle ar = (side == 0) ? leftR : rightR;
        bool hov = CheckCollisionPointRec(mouse, ar);
        Color bg = hov ? accent
                 : rowSel ? Color{ 255, 255, 255, 34 }
                          : Color{ 18, 28, 46, 175 };
        Color bd = hov ? WHITE
                 : rowSel ? Color{ accent.r, accent.g, accent.b, 180 }
                          : Color{ 120, 152, 194, 110 };
        Color gl = hov ? Color{ 12, 16, 24, 255 }
                 : rowSel ? WHITE : kUi.textSecondary;
        DrawRectangleRounded(ar, 0.30f, 4, WithAlpha(bg, alpha));
        DrawRectangleRoundedLinesEx(ar, 0.30f, 4, 1.1f, WithAlpha(bd, alpha));
        const char* g = (side == 0) ? "<" : ">";
        int f = std::clamp(static_cast<int>(ar.height * 0.72f), 11, 16);
        int gw = UiMeasureText(g, f);
        UiDrawText(g, static_cast<int>(ar.x + (ar.width - static_cast<float>(gw)) * 0.5f),
                 static_cast<int>(ar.y + (ar.height - static_cast<float>(f)) * 0.5f),
                 f, WithAlpha(gl, alpha));
    }
}

// Implemented in hud_deathmatch.inl (included at the end of this file)
void DrawCityPlan(Rectangle box, DmCity city, uint32_t seed);
void DrawCenteredCrisp(const char* txt, float cx, float y, int font, Color c, float alpha, int thick);
const char* VoiceModeLabel(VoiceMode m); // hud_voice.inl
Rectangle VoiceTabArea(const struct MainMenuLayout& L);
void DmFormatText(DmWinFormat f, int timeSec, int kills, char* buf, size_t n);
int  CyclePreset(int cur, const int* values, int count, int delta);

// Another city always comes with another plan, also when coming back to a city already seen
void CycleCity(Settings& s, int delta) {
    s.dmCity     = static_cast<DmCity>((static_cast<int>(s.dmCity) + delta + kDmCityCount) % kDmCityCount); // The weather stays the chosen one
    s.dmCitySeed = NextCitySeed(s.dmCitySeed, static_cast<uint32_t>(GetRandomValue(0, 0x7FFFFFFF)));
}

// ============================================================================
// Menu Row Enums & Responsive Layout Helpers
// ============================================================================

enum MainRow : int {
    RowStart = 0,
    RowMulti,
    RowOptions,
    RowQuit,
    RowCount,
    RowPilot = RowCount, // Card of the pilot, below the lines
    RowCountAll
};

// Options of the "Graphismes" and "Affichage" tabs, also used by the pause menu
enum OptionId : int {
    OptLevel = 0,
    OptVisualQuality,
    OptReflections,
    OptShadows,
    OptCityDetail,
    OptRenderScale,
    OptFpsTarget,
    OptLightMode,
    OptSteady,
    OptCelShading,
    OptInkOutlines,
    OptPostProcess,
    OptAntiAliasing,
    OptBlood,
    OptAutoUpdate,
    OptMeasure,
    OptBenchmark,
    OptChaseMirror,
    OptProximityRadar,
    OptFullscreen,
    OptCamera,
    OptUnit,
    OptShowNames,
    OptShowFps,
    OptVsync,
    OptFpsLimit,
    OptBack
};

constexpr int kGfxRows[] = { OptLevel, OptVisualQuality, OptReflections, OptShadows, OptCityDetail, OptRenderScale, OptLightMode, OptFpsTarget, OptSteady,
                             OptCelShading, OptInkOutlines, OptPostProcess, OptAntiAliasing, OptMeasure, OptBenchmark, OptBack };
constexpr int kSysRows[] = { OptChaseMirror, OptProximityRadar, OptShowNames, OptBlood, OptCamera, OptUnit, OptAutoUpdate,
                             OptFullscreen, OptVsync, OptFpsLimit, OptShowFps, OptBack };
constexpr int kGfxRowCount = static_cast<int>(sizeof(kGfxRows) / sizeof(kGfxRows[0]));
constexpr int kSysRowCount = static_cast<int>(sizeof(kSysRows) / sizeof(kSysRows[0]));

int OptionAt(int tab, int row) {
    if (tab == 3) return kSysRows[std::clamp(row, 0, kSysRowCount - 1)];
    return kGfxRows[std::clamp(row, 0, kGfxRowCount - 1)];
}

const char* OptionLabel(int id) {
    switch (id) {
        case OptLevel:          return "Niveau graphique";
        case OptVisualQuality:  return "Ciel & Reflexions";
        case OptReflections:    return "Reflets au sol";
        case OptShadows:        return "Ombres";
        case OptCityDetail:     return "Detail de la ville";
        case OptRenderScale:    return "Definition interne";
        case OptFpsTarget:      return "FPS vises";
        case OptLightMode:      return "Rendu allege";
        case OptSteady:         return "Image stable";
        case OptCelShading:     return "Cel-Shading (BD)";
        case OptInkOutlines:    return "Contours encres";
        case OptPostProcess:    return "Post-Processing";
        case OptAntiAliasing:   return "Anti-Aliasing";
        case OptBlood:          return "Sang";
        case OptAutoUpdate:     return "Mise a jour auto";
        case OptMeasure:        return "Trouver le niveau conseille";
        case OptBenchmark:      return "Mesurer les FPS";
        case OptChaseMirror:    return "Retro Poursuite";
        case OptProximityRadar: return "Radar Proximite";
        case OptFullscreen:     return "Plein Ecran [F11]";
        case OptCamera:         return "Camera par defaut";
        case OptUnit:           return "Unite Vitesse";
        case OptShowNames:      return "Noms des voitures";
        case OptShowFps:        return "Compteur FPS";
        case OptVsync:          return "Synchronisation VSync";
        case OptFpsLimit:       return "Limite FPS";
        default:                return "";
    }
}

const char* OptionHelp(int id) {
    switch (id) {
        case OptLevel:          return "Regle d'un coup les six lignes suivantes. Ultra : tout au maximum. Performance : le plus d'images par seconde.";
        case OptVisualQuality:  return "Realiste : ciel atmospherique multicouche et reflets Fresnel. Standard : leger.";
        case OptReflections:    return "Complets, legers (immeubles proches, moitie moins fins) ou coupes.";
        case OptShadows:        return "Completes, legeres (bords moins doux) ou coupees.";
        case OptCityDetail:     return "Distance a partir de laquelle les immeubles sont simplifies.";
        case OptRenderScale:    return "Finesse de l'image 3D, en % de celle de l'ecran. Les textes restent nets.";
        case OptLightMode:      return "Une seule passe de finition, arbres et mobilier simplifies : pour les PC modestes.";
        case OptSteady:         return "Les lignes fines (grilles, cables, balcons) ne scintillent plus. Demande l'anticrenelage.";
        case OptFpsTarget:      return "Baisse la finesse de la 3D quand le PC ne suit pas, la remonte des qu'il respire. Au-dela de l'ecran, couper la VSync.";
        case OptCelShading:     return "Look BD : ombrage en 3 bandes, ombres froides, reflets nets et demi-teintes.";
        case OptInkOutlines:    return "Contours encres autour des voitures proches (exclusif avec Cel-Shading).";
        case OptPostProcess:    return "Bloom, ACES, etalonnage des couleurs, vignette et aberration chromatique.";
        case OptAntiAliasing:   return "Antialiasing : MSAA 4x, FXAA (passe rapide) ou OFF.";
        case OptBlood:          return "Eclaboussures rouges et gouttes sur l'ecran quand un pieton est touche. Coupe : poussiere et confettis.";
        case OptAutoUpdate:     return "Cherche une version plus recente sur GitHub au lancement, l'installe et relance le jeu.";
        case OptMeasure:        return "Mesure ce PC pendant quelques secondes, puis choisit le niveau graphique.";
        case OptBenchmark:      return "Mesure chaque niveau dans les trois villes, environ 4 minutes, et ecrit le resultat dans un fichier.";
        case OptChaseMirror:    return "Affiche le retroviseur en haut au centre en vue Poursuite (toujours present en Cockpit).";
        case OptProximityRadar: return "Signale la direction des voitures toutes proches, a cote de la barre de vie.";
        case OptFullscreen:     return "Plein ecran sans bordure (F11 a tout moment).";
        case OptCamera:         return "Vue camera par defaut, memorisee automatiquement.";
        case OptUnit:           return "Vitesse affichee en KM/H ou en MPH.";
        case OptShowNames:      return "Affiche le nom et la vie au-dessus des voitures adverses.";
        case OptShowFps:        return "Affiche un compteur discret FPS et temps de frame (ms) en jeu et dans les menus.";
        case OptVsync:          return "Synchronisation verticale (evite le dechirement d'image, cale sur la frequence ecran).";
        case OptFpsLimit:       return "Plafond de framerate (60, 120, 144, 240 FPS ou Illimite). Physique toujours fixe a 120 Hz.";
        case OptBack:           return "Revient au menu principal (Echap).";
        default:                return "";
    }
}

// The switch behind an on / off option, nullptr for the others
bool* OptionFlag(Settings& s, int id) {
    switch (id) {
        case OptLightMode:      return &s.lightMode;
        case OptSteady:         return &s.steadyImage;
        case OptCelShading:     return &s.celShading;
        case OptInkOutlines:    return &s.inkOutlines;
        case OptPostProcess:    return &s.postProcessing;
        case OptBlood:          return &s.showBlood;
        case OptAutoUpdate:     return &s.autoUpdate;
        case OptChaseMirror:    return &s.chaseRearviewMirror;
        case OptProximityRadar: return &s.proximityRadar;
        case OptFullscreen:     return &s.fullscreen;
        case OptShowNames:      return &s.showDriverNames;
        case OptShowFps:        return &s.showFps;
        case OptVsync:          return &s.vsync;
        default:                return nullptr;
    }
}
bool OptionIsOn(const Settings& s, int id, bool& on) {
    const bool* f = OptionFlag(const_cast<Settings&>(s), id); // Only read here
    if (f) on = *f;
    return f != nullptr;
}

std::string OptionValue(const Settings& s, int id) {
    static const char* kThree[3] = { "COUPES", "LEGERS", "COMPLETS" };
    static const char* kShadow[3] = { "COUPEES", "LEGERES", "COMPLETES" };
    static const char* kDetail[4] = { "BAS", "MOYEN", "ELEVE", "ULTRA" };
    switch (id) {
        case OptLevel:         return GraphicsLevelLabel(GetGraphicsLevel(s));
        case OptVisualQuality: return VisualQualityLabel(s.visualQuality);
        case OptReflections:   return kThree[std::clamp(s.reflections, 0, 2)];
        case OptShadows:       return kShadow[std::clamp(s.shadows, 0, 2)];
        case OptCityDetail:    return kDetail[std::clamp(s.cityDetail, 0, 3)];
        case OptRenderScale:   return std::to_string(s.renderScale) + " %";
        case OptFpsTarget:     return FpsTargetLabel(s.fpsTarget);
        case OptAntiAliasing:  return AntiAliasingLabel(s.antialiasing);
        case OptCamera:        return CameraModeLabel(s.cameraMode);
        case OptFpsLimit:      return FpsLimitLabel(s.fpsLimit);
        case OptUnit:          return SpeedUnitLabel(s.speedUnit);
        default:               return "";
    }
}

MenuAction ChangeOption(Settings& s, int id, int delta) {
    if (bool* flag = OptionFlag(s, id)) {
        *flag = !*flag;
        if (id == OptCelShading && s.celShading)   s.inkOutlines = false;
        if (id == OptInkOutlines && s.inkOutlines) s.celShading = false;
        return id == OptFullscreen ? MenuAction::ToggleFullscreen : MenuAction::SettingsChanged;
    }
    auto wrap = [&](int v, int count) { return (v + delta + count) % count; };
    switch (id) {
        case OptLevel: {
            const GraphicsLevel l = GetGraphicsLevel(s);
            ApplyGraphicsLevel(s, l == GraphicsLevel::Custom ? (delta > 0 ? kGraphicsLevelCount - 1 : 0) : wrap(static_cast<int>(l), kGraphicsLevelCount));
            break;
        }
        case OptVisualQuality: s.visualQuality = (s.visualQuality == VisualQuality::Realistic) ? VisualQuality::Standard : VisualQuality::Realistic; break;
        case OptReflections:   s.reflections = wrap(s.reflections, 3); break;
        case OptShadows:       s.shadows     = wrap(s.shadows, 3); break;
        case OptCityDetail:    s.cityDetail  = wrap(s.cityDetail, 4); break;
        case OptRenderScale:   s.renderScale = std::clamp(s.renderScale + delta * kGfx.scaleStep, kGfx.scaleMin, 100); break;
        case OptFpsTarget: {
            const int at = static_cast<int>(std::find(std::begin(kFpsTargets), std::end(kFpsTargets), s.fpsTarget) - std::begin(kFpsTargets));
            s.fpsTarget = kFpsTargets[wrap(at % kFpsTargetCount, kFpsTargetCount)];
            break;
        }
        case OptAntiAliasing:  s.antialiasing = static_cast<AntiAliasing>(wrap(static_cast<int>(s.antialiasing), kAntiAliasingCount)); break;
        case OptCamera:        s.cameraMode = static_cast<CameraMode>(wrap(static_cast<int>(s.cameraMode), kCameraModeCount)); break;
        case OptUnit:          s.speedUnit = (s.speedUnit == SpeedUnit::MPH) ? SpeedUnit::KMH : SpeedUnit::MPH; break;
        case OptFpsLimit: {
            static constexpr int kFpsPresets[5] = { 60, 120, 144, 240, 0 };
            int idx = 1;
            for (int k = 0; k < 5; ++k) if (kFpsPresets[k] == s.fpsLimit) idx = k;
            s.fpsLimit = kFpsPresets[wrap(idx, 5)];
            break;
        }
        case OptMeasure: return MenuAction::MeasureGraphics;
        case OptBenchmark: return MenuAction::Benchmark;
        default:         return MenuAction::None;
    }
    return MenuAction::SettingsChanged;
}
enum AudioOptRow : int {
    AudSfxVolume = 0,
    AudMusicVolume,
    AudMusicMode,
    AudMusicTrack,
    AudBack,
    AudCount
};

enum ControlsRow : int {
    CtrlKbSens = 0,
    CtrlGpSens,
    CtrlGpDeadzone,
    CtrlFirstBind,
    CtrlResetDefaults = CtrlFirstBind + kActionCount,
    CtrlBack,
    CtrlCount
};

enum PauseRow : int {
    PauseResume = 0,
    PauseRestart,
    PauseCamera,
    PauseMirror,
    PauseGfxLevel,
    PauseVisualQuality,
    PauseReflections,
    PauseShadows,
    PauseCityDetail,
    PauseRenderScale,
    PauseCelShading,
    PauseInkOutlines,
    PausePostProcess,
    PauseAntiAliasing,
    PauseSfxVol,
    PauseMusicVol,
    PauseMusicNext,
    PauseVoice,
    PauseReturnMenu,
    PauseRowCount
};

// Graphics option behind a row of the pause menu, or -1
int PauseOption(int row) {
    switch (row) {
        case PauseMirror:        return OptChaseMirror;
        case PauseGfxLevel:      return OptLevel;
        case PauseVisualQuality: return OptVisualQuality;
        case PauseReflections:   return OptReflections;
        case PauseShadows:       return OptShadows;
        case PauseCityDetail:    return OptCityDetail;
        case PauseRenderScale:   return OptRenderScale;
        case PauseCelShading:    return OptCelShading;
        case PauseInkOutlines:   return OptInkOutlines;
        case PausePostProcess:   return OptPostProcess;
        case PauseAntiAliasing:  return OptAntiAliasing;
        default:                 return -1;
    }
}

// One left column: the right side of the screen stays open on the city
struct MainMenuLayout {
    UiMetrics m;
    float leftPanelX, leftPanelY, leftPanelW, leftPanelH;
    float rowX, rowW;
    float cardsY;
    float headerH;
    float mainRowH, mainRowStep;
    float descY, descH, bottomBarH;
};

MainMenuLayout ComputeMainMenuLayout() {
    MainMenuLayout L{};
    L.m = ComputeUiMetrics();
    const float sw = L.m.sw, sh = L.m.sh, sc = L.m.scale;
    L.bottomBarH = std::round(30.0f * sc);
    L.descH      = std::round(26.0f * sc);
    L.descY      = sh - L.bottomBarH - L.descH - 4.0f;
    L.leftPanelX = std::round(18.0f * sc);
    L.leftPanelY = std::round(96.0f * sc);
    L.leftPanelW = std::min(std::clamp(sw * 0.405f, 424.0f, 620.0f), sw - L.leftPanelX * 2.0f);
    L.leftPanelH = std::max(260.0f, L.descY - L.leftPanelY - 8.0f);
    const float innerPad = std::round(10.0f * sc);
    L.rowX       = L.leftPanelX + innerPad;
    L.rowW       = L.leftPanelW - innerPad * 2.0f;
    L.cardsY     = L.leftPanelY + innerPad;
    L.headerH    = std::clamp(std::round(20.0f * sc), 16.0f, 24.0f);
    L.mainRowStep = std::min(std::round(76.0f * sc), (L.leftPanelH - innerPad * 2.0f) / (static_cast<float>(RowCount) + 1.6f));
    L.mainRowH    = L.mainRowStep - std::round(8.0f * sc);
    return L;
}

Rectangle MainRowRect(const MainMenuLayout& L, int row) {
    return Rectangle{ L.rowX, L.cardsY + static_cast<float>(row) * L.mainRowStep, L.rowW, L.mainRowH };
}

Rectangle PilotCardRect(const MainMenuLayout& L) { // One more line of the main menu: opens the Garage
    return Rectangle{ L.rowX, L.cardsY + static_cast<float>(RowPilot) * L.mainRowStep + 6.0f * L.m.scale, L.rowW, std::round(84.0f * L.m.scale) };
}

Rectangle OptTabRect(const MainMenuLayout& L, int tab) {
    static constexpr int kPlace[5] = { 0, 2, 4, 1, 3 }; // Graphismes, Affichage, Audio, Voix, Controles
    const float gap = std::round(5.0f * L.m.scale);
    const float w   = (L.rowW - gap * 4.0f) / 5.0f;
    const float h   = std::clamp(std::round(32.0f * L.m.scale), 28.0f, 40.0f);
    return Rectangle{ L.rowX + static_cast<float>(kPlace[tab]) * (w + gap), L.cardsY, w, h };
}

int OptRowCount(int tab) {
    return (tab == 2) ? static_cast<int>(CtrlCount) : (tab == 1) ? static_cast<int>(AudCount) : (tab == 3) ? kSysRowCount : kGfxRowCount;
}

float OptRowHeight(const MainMenuLayout& L, int tab) {
    const int count = OptRowCount(tab);
    const float tabH = OptTabRect(L, 0).height;
    const float top  = L.cardsY + tabH + std::round(10.0f * L.m.scale);
    const float extraBottom = (tab == 1) ? std::round(86.0f * L.m.scale) : 8.0f;
    const float avail = std::max(200.0f, (L.leftPanelY + L.leftPanelH - 10.0f - extraBottom) - top - 3.0f * L.headerH);
    return std::clamp(avail / static_cast<float>(count), 19.0f, 38.0f);
}

float OptRowY(const MainMenuLayout& L, int row, int tab) {
    const float tabH = OptTabRect(L, 0).height;
    const float top  = L.cardsY + tabH + std::round(10.0f * L.m.scale);
    const float optH = OptRowHeight(L, tab);
    int headersBefore = 1;
    if (tab == 0) {
        if (row >= 7)                headersBefore++; // Below the five heavy options and the automatic definition
        if (row >= kGfxRowCount - 1) headersBefore++;
    } else if (tab == 3) {
        if (row >= 7)                headersBefore++;
        if (row >= kSysRowCount - 1) headersBefore++;
    } else if (tab == 1) {
        if (row >= AudMusicVolume) headersBefore++;
        if (row >= AudBack)        headersBefore++;
    } else {
        if (row >= CtrlFirstBind)     headersBefore++;
        if (row >= CtrlResetDefaults) headersBefore++;
    }
    return top + static_cast<float>(row) * optH + static_cast<float>(headersBefore) * L.headerH;
}

Rectangle OptRowRect(const MainMenuLayout& L, int row, int tab) {
    return Rectangle{ L.rowX, OptRowY(L, row, tab), L.rowW, OptRowHeight(L, tab) - 2.0f };
}

Rectangle OptArrowRect(const MainMenuLayout& L, int row, bool rightSide, int tab) {
    const Rectangle rr = OptRowRect(L, row, tab);
    float h  = std::clamp(rr.height - 6.0f, 16.0f, 24.0f);
    float w  = std::round(24.0f * L.m.scale);
    float y  = rr.y + (rr.height - h) * 0.5f;
    float xr = rr.x + rr.width - w - 6.0f;
    float xl = xr - w - 5.0f;
    return Rectangle{ rightSide ? xr : xl, y, w, h };
}

Rectangle OptSliderRect(const MainMenuLayout& L, int row, int tab) {
    const Rectangle rr = OptRowRect(L, row, tab);
    float w = std::clamp(rr.width * 0.34f, 118.0f, 210.0f);
    float x = rr.x + rr.width - w - 12.0f;
    return Rectangle{ x, rr.y + 2.0f, w, rr.height - 4.0f };
}

Rectangle OptToggleRect(const MainMenuLayout& L, int row, int tab) {
    const Rectangle rr = OptRowRect(L, row, tab);
    float h = std::clamp(rr.height - 8.0f, 16.0f, 22.0f);
    float w = std::round(h * 2.25f);
    return Rectangle{ rr.x + rr.width - w - 10.0f, rr.y + (rr.height - h) * 0.5f, w, h };
}

// Cell of a key (column 0-1 keyboard and mouse, 2 gamepad) in the "Controles" tab
Rectangle BindCellRect(const MainMenuLayout& L, int row, int column) {
    const Rectangle rr = OptRowRect(L, row, 2);
    const float w = std::floor(rr.width * 0.20f), gap = 4.0f;
    return Rectangle{ rr.x + rr.width - static_cast<float>(3 - column) * (w + gap), rr.y + 2.0f, w, rr.height - 4.0f };
}

Rectangle OptMusicNextBtnRect(const MainMenuLayout& L) {
    float cardY = OptRowY(L, AudBack, 1) + OptRowHeight(L, 1) + std::round(10.0f * L.m.scale);
    float cardH = std::round(64.0f * L.m.scale);
    float btnW  = std::round(124.0f * L.m.scale);
    float btnH  = std::round(28.0f * L.m.scale);
    return Rectangle{ L.rowX + L.rowW - btnW - 10.0f, cardY + (cardH - btnH) * 0.5f, btnW, btnH };
}

const char* MainRowHelp(int row) {
    switch (row) {
        case RowStart:   return "Choix du vehicule, de la ville, de l'ambiance et des regles, puis combat contre les IA.";
        case RowMulti:   return "Le multijoueur en ligne et LAN arrivera dans une prochaine version.";
        case RowOptions: return "Graphismes, audio & musique (43 pistes), voix entre joueurs et controles clavier / manette.";
        case RowQuit:    return "Ferme l'application.";
        case RowPilot:   return "Garage : apparence, peinture, accessoire, klaxon et effet de kill de chacun des trois vehicules.";
        default:         return "";
    }
}

const char* OptRowHelp(int row, int tab) {
    if (tab == 2) {
        switch (row) {
            case CtrlKbSens:        return "Sensibilite de direction au clavier (0.6x a 1.5x). Glissez ou utilisez < >.";
            case CtrlGpSens:        return "Sensibilite du stick gauche manette (0.6x a 1.5x). Glissez ou utilisez < >.";
            case CtrlGpDeadzone:    return "Zone morte du stick gauche manette (0.08 a 0.28) pour eliminer le drift.";
            case CtrlResetDefaults: return "Restaure la sensibilite, la zone morte et toutes les touches par defaut.";
            case CtrlBack:          return "Revient au menu principal (Echap).";
            default:                return "Gauche / Droite : colonne.  Entree ou clic : changer.  Suppr : effacer.  Une touche deja prise est echangee.";
        }
    }
    if (tab == 1) {
        switch (row) {
            case AudSfxVolume:    return "Volume moteurs, armes, pluie et effets sonores (glissez la barre ou < >).";
            case AudMusicVolume:  return "Volume bande-son 100% procedurale (0..100%, defaut 40%).";
            case AudMusicMode:    return "Auto selon le combat, Aleatoire, Boucle ou Manuel (01..43).";
            case AudMusicTrack:   return "Parcourt les 43 pistes originales (menus, FM, percussions, synthe sombre, cyberpunk).";
            case AudBack:         return "Revient au menu principal (Echap).";
            default:              return "";
        }
    }
    return OptionHelp(OptionAt(tab, row));
}

} // namespace

// ============================================================================
// Lifecycle, Animations & Music Toast
// ============================================================================

void HudAndMenus::ResetSelection() {
    mainIdx_        = 0;
    optionsIdx_     = 0;
    optionsTab_     = 0;
    inOptionsMenu_  = false;
    rebindingRow_   = -1;
    overlayFade_    = 0.0f;
    draggingSlider_ = -1;
    voicePanel_     = voiceShot_ == 2;
    voiceIdx_       = 0;
    voiceDrag_      = -1;
    voiceAskIdx_    = 2;
    voiceAskTime_   = 0.0f;
    mpIdx_          = 0;
    lobbyIdx_       = 0;
    pauseIdx_       = 0;
    resultsIdx_     = 0;
}

void HudAndMenus::ShowMusicToast(int trackIndex) {
    musicToastTrack_ = std::clamp(trackIndex, 0, kMusicTrackCount - 1);
    musicToastTimer_ = kMusic.toastDurationSec;
}

void HudAndMenus::UpdateMusicToast(float dt) {
    float cdt = std::clamp(dt, 0.0f, 0.08f);
    uiTime_ += cdt;
    overlayFade_ = std::min(1.0f, overlayFade_ + cdt * 5.8f);

    static constexpr float kPlace[5] = { 0.0f, 2.0f, 4.0f, 1.0f, 3.0f };
    tabAnim_ += (kPlace[optionsTab_] - tabAnim_) * std::min(1.0f, cdt * 14.0f);

    noticeTimer_ = std::max(0.0f, noticeTimer_ - cdt);
    if (musicToastTimer_ > 0.0f) {
        musicToastTimer_ = std::max(0.0f, musicToastTimer_ - cdt);
    }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        draggingSlider_ = -1;
    }
    hudDrawnThisFrame_ = false;
}

void HudAndMenus::DrawMusicToast() const {
    if (musicToastTimer_ <= 0.001f || musicToastTrack_ < 0 || musicToastTrack_ >= kMusicTrackCount) return;

    const UiMetrics m = ComputeUiMetrics();
    const float sc = m.scale;
    const MusicTrackInfo& info = GetMusicTrackInfo(musicToastTrack_);
    const float dur = kMusic.toastDurationSec;
    const float elapsed = dur - musicToastTimer_;

    float alpha = 1.0f;
    float slideX = 0.0f;
    if (elapsed < 0.24f) {
        float t = std::clamp(elapsed / 0.24f, 0.0f, 1.0f);
        float ease = 1.0f - (1.0f - t) * (1.0f - t);
        alpha = ease;
        slideX = (1.0f - ease) * 28.0f * sc;
    } else if (musicToastTimer_ < 0.55f) {
        alpha = std::clamp(musicToastTimer_ / 0.55f, 0.0f, 1.0f);
        slideX = (1.0f - alpha) * 16.0f * sc;
    }

    char line1[80];
    std::snprintf(line1, sizeof(line1), "%02d/43  %s", info.id + 1, info.title);
    char line2[72];
    std::snprintf(line2, sizeof(line2), "%s  |  %.0f BPM", MusicCategoryLabel(info.category), info.bpm);

    int f1 = std::clamp(static_cast<int>(std::round(14.0f * sc)), 12, 18);
    int f2 = std::clamp(static_cast<int>(std::round(11.0f * sc)), 10, 14);
    int w1 = UiMeasureText(line1, f1);
    int w2 = UiMeasureText(line2, f2);
    float iconW = std::round(32.0f * sc);
    float pw = std::max(std::round(236.0f * sc), static_cast<float>(std::max(w1, w2)) + iconW + std::round(24.0f * sc));
    float ph = std::round(44.0f * sc);

    float px = m.sw - pw - m.pad + slideX;
    float py = hudDrawnThisFrame_ ? toastAnchorY_ : (m.pad + std::round(36.0f * sc));

    DrawGlassCard({ px, py, pw, ph }, 0.22f, kUi.bgPanel,
                  Color{ kUi.magenta.r, kUi.magenta.g, kUi.magenta.b, 170 },
                  kUi.magenta, false, alpha, true);

    // Animated equalizer bars icon (procedural 3-bar audio meter)
    float bx = px + std::round(12.0f * sc);
    float baseY = py + ph - std::round(10.0f * sc);
    for (int b = 0; b < 3; ++b) {
        float wave = 0.40f + 0.60f * std::fabs(std::sin(uiTime_ * (7.0f + b * 2.1f) + b * 1.4f));
        float bh = std::round((7.0f + 13.0f * wave) * sc);
        float bw = std::round(3.5f * sc);
        Color bc = (b == 1) ? kUi.gold : kUi.magenta;
        DrawRectangleRounded({ bx + b * (bw + 2.5f), baseY - bh, bw, bh }, 0.5f, 3, WithAlpha(bc, alpha));
    }

    int tx = static_cast<int>(px + iconW + std::round(6.0f * sc));
    DrawCrispText(line1, tx, static_cast<int>(py + std::round(7.0f * sc)), f1,
                  WithAlpha(kUi.textPrimary, alpha), WithAlpha(BLACK, alpha), 1);
    UiDrawText(line2, tx, static_cast<int>(py + std::round(25.0f * sc)), f2,
             WithAlpha(kUi.info, alpha));
}

void HudAndMenus::DrawBenchmark(const BenchmarkReport& report, const std::string& path) const {
    const float W = static_cast<float>(GetScreenWidth()), H = static_cast<float>(GetScreenHeight()), k = std::min(W / 1280.0f, H / 720.0f);
    auto text = [&](const std::string& s, float x, float y, float size, Color c, int align) { // -1 left, 0 centred, 1 right
        const int f = std::max(10, static_cast<int>(size * k)), w = UiMeasureText(s.c_str(), f);
        UiDrawText(s.c_str(), static_cast<int>(x - (align == 0 ? 0.5f : align > 0 ? 1.0f : 0.0f) * static_cast<float>(w)), static_cast<int>(y), f, c);
    };
    std::vector<std::string> cities, names;
    for (const BenchmarkRow& r : report.rows) {
        if (std::find(cities.begin(), cities.end(), r.city) == cities.end()) cities.push_back(r.city);
        if (std::find(names.begin(), names.end(), r.name) == names.end())    names.push_back(r.name);
    }
    const float x0 = W * 0.5f - 480.0f * k, col = 230.0f * k;
    float y = 70.0f * k;
    text(report.complete ? "MESURE DES FPS TERMINEE" : "MESURE DES FPS INTERROMPUE", W * 0.5f, y, 34.0f, WHITE, 0);
    y += 80.0f * k;
    for (size_t c = 0; c < cities.size(); ++c) text(cities[c], x0 + 500.0f * k + col * static_cast<float>(c), y, 20.0f, kUi.textSecondary, 1);
    y += 40.0f * k;
    for (const std::string& n : names) {
        text(n, x0, y, 20.0f, WHITE, -1);
        for (const BenchmarkRow& r : report.rows) {
            if (r.name != n) continue;
            const float x = x0 + 500.0f * k + col * static_cast<float>(std::find(cities.begin(), cities.end(), r.city) - cities.begin());
            const Color c = r.fps >= 200.0f ? kUi.success : r.fps >= 60.0f ? WHITE : kUi.danger;
            text(TextFormat("%.0f FPS", r.fps), x, y, 20.0f, c, 1);
            text(TextFormat("1%% bas : %.0f", r.low), x, y + 23.0f * k, 13.0f, kUi.textSecondary, 1);
        }
        y += 52.0f * k;
    }
    y += 26.0f * k;
    text(path.empty() ? "Le fichier n'a pas pu etre ecrit." : "Resultat complet a envoyer :", W * 0.5f, y, 18.0f, kUi.textSecondary, 0);
    if (!path.empty()) text(path, W * 0.5f, y + 28.0f * k, 18.0f, kUi.gold, 0);
    text("Appuyez sur une touche pour revenir au menu", W * 0.5f, H - 50.0f * k, 16.0f, kUi.textSecondary, 0);
}

void HudAndMenus::DrawNotice() const {
    if (noticeTimer_ <= 0.0f || notice_.empty()) return;
    const UiMetrics m = ComputeUiMetrics();
    const float a = std::min(1.0f, noticeTimer_ * 2.0f);
    const int f = std::clamp(static_cast<int>(std::round(16.0f * m.scale)), 13, 24);
    const float w = static_cast<float>(UiMeasureText(notice_.c_str(), f)) + 44.0f * m.scale, h = 40.0f * m.scale;
    const Rectangle r{ (m.sw - w) * 0.5f, m.pad, w, h };
    DrawGlassCard(r, 0.3f, kUi.bgPanel, kUi.info, kUi.info, false, a, true);
    DrawCrispText(notice_.c_str(), static_cast<int>(r.x + 22.0f * m.scale), static_cast<int>(r.y + (h - static_cast<float>(SnapPixelFont(f))) * 0.5f), f,
                  WithAlpha(WHITE, a), WithAlpha(BLACK, a), 1);
}

float HudAndMenus::GreyAmount(const DeathmatchWorld& dm) {
    if (dm.IsMatchOver())          return std::clamp(dm.GetEndTime() / 0.60f, 0.0f, 1.0f);
    if (dm.GetCountdown() > 0.0f)  return 1.0f;
    return std::clamp((dm.GetGoTimer() - 0.45f) / 0.55f, 0.0f, 1.0f); // Colours come back with GO
}

// Skyline of the city about to be played, whose windows light up as the loading goes on
namespace { struct SkylineLook { Color top, low, far, near, window; }; }

static const SkylineLook& SkylineOf(int city) {
    static const SkylineLook kLooks[3] = {
        { Color{   8,  8, 22, 255 }, Color{  88, 34, 92, 255 }, Color{ 34, 22, 56, 255 }, Color{ 10, 9, 20, 255 }, Color{ 255, 196, 120, 255 } },
        { Color{  38, 60, 116, 255 }, Color{ 246, 150, 104, 255 }, Color{ 150, 92, 116, 255 }, Color{ 34, 28, 52, 255 }, Color{ 255, 224, 160, 255 } },
        { Color{   6, 14, 24, 255 }, Color{  38, 92, 104, 255 }, Color{ 18, 46, 58, 255 }, Color{  6, 14, 22, 255 }, Color{ 255, 214, 140, 255 } }
    };
    return kLooks[std::clamp(city, 0, 2)];
}

void HudAndMenus::DrawCityBackdrop(int city, float progress) const {
    const int       c = std::clamp(city, 0, 2);
    const SkylineLook& k = SkylineOf(c);
    const UiMetrics m = ComputeUiMetrics();
    const float     done = std::clamp(progress, 0.0f, 1.0f);
    const int       W = static_cast<int>(m.sw), H = static_cast<int>(m.sh);
    DrawRectangleGradientV(0, 0, W, static_cast<int>(m.sh * 0.80f) + 1, k.top, k.low);
    auto rnd = [](uint32_t v) { v ^= v >> 15; v *= 2246822519u; v ^= v >> 13; v *= 3266489917u; v ^= v >> 16; return static_cast<float>(v & 0xFFFFu) / 65535.0f; };
    for (int layer = 0; layer < 2; ++layer) {
        float x = -10.0f * m.scale - (layer ? 30.0f * m.scale : 0.0f);
        const float unit = m.sh / 100.0f, base = m.sh * (layer ? 0.86f : 0.80f);
        for (uint32_t i = 0; x < m.sw; ++i) {
            const uint32_t id = i * 97u + static_cast<uint32_t>(layer) * 5003u + static_cast<uint32_t>(c) * 90001u + 17u;
            const float bw = unit * (6.0f + 7.0f * rnd(id)), bh = unit * ((layer ? 12.0f : 26.0f) + (c == 1 ? 18.0f : 34.0f) * rnd(id + 1u) * rnd(id + 2u));
            DrawRectangleRec({ std::floor(x), std::floor(base - bh), std::ceil(bw), std::ceil(m.sh - base + bh) }, layer ? k.near : k.far);
            if (rnd(id + 3u) > 0.6f) DrawRectangleRec({ x + bw * 0.47f, base - bh - unit * 5.0f, std::max(1.0f, unit * 0.22f), unit * 5.0f }, layer ? k.near : k.far);
            const float ww = unit * 0.62f, wh = unit * 0.85f, sx = unit * 1.35f, sy = unit * 2.0f;
            for (float wy = base - bh + sy; layer && wy < m.sh * 0.98f; wy += sy) for (float wx = x + sx * 0.6f; wx + ww < x + bw - sx * 0.3f; wx += sx) {
                const float r = rnd(static_cast<uint32_t>(wx * 13.0f) * 31u + static_cast<uint32_t>(wy * 7.0f) + id);
                if (r > 0.52f * done) continue; // One more window for each step
                DrawRectangleRec({ std::floor(wx), std::floor(wy), std::ceil(ww), std::ceil(wh) }, Fade(k.window, 0.45f + 0.5f * rnd(static_cast<uint32_t>(r * 9e6f))));
            }
            x += bw + unit * (layer ? 0.4f : 1.6f) * rnd(id + 4u);
        }
    }
    DrawRectangleGradientV(0, static_cast<int>(m.sh * 0.52f), W, H - static_cast<int>(m.sh * 0.52f), Fade(BLACK, 0.0f), Fade(BLACK, 0.88f));
}

void HudAndMenus::DrawLoadingScreen(int city, const char* step, float progress, bool canLeave) const {
    static const char* kTips[] = {
        "Tire sur un immeuble affaibli : il peut s'effondrer sur les autres.", "Garde tes leurres pour les missiles, pas pour la mitrailleuse.",
        "La nitro sert aussi a s'enfuir.", "Les camions-citernes explosent : reste loin, ou attire un rival a cote.",
        "Ramasse les pads orange pour trouver une arme lourde.", "Le harpon accroche la voiture visee.",
        "Pousse un rival contre un mur : le plaquage peut le tuer.", "Une roquette renverse l'immeuble de l'autre cote, la mitrailleuse le fait tomber vers toi.",
        "Tiens un long derapage au frein a main : il remplit la nitro.", "L'arme d'une borne se voit de loin : choisis celle qui te manque.",
        "Relache la gachette avant la surchauffe : la Gatling refroidit plus vite qu'elle ne se debloque.", "Le camion du convoi blinde porte la frappe orbitale : detruis-le et ramasse-la.",
        "Leurres laches a la derniere demi-seconde : le missile repart vers celui qui l'a tire.", "Un virage serre juste avant l'impact fait rater le missile.",
        "Switch t'echange avec une autre voiture au hasard : garde-le pour quand un missile arrive.",
        "Une frappe orbitale arrive ? Quitte les cercles rouges, ou descends dans un tunnel.", "Patate chaude sur le toit : touche une autre voiture avant la fin du compte a rebours." };
    DrawCityBackdrop(city, progress);
    const int       c = std::clamp(city, 0, 2);
    const SkylineLook& k = SkylineOf(c);
    const UiMetrics m = ComputeUiMetrics();
    const float     done = std::clamp(progress, 0.0f, 1.0f), t = static_cast<float>(GetTime());
    const int   f1 = std::clamp(static_cast<int>(std::round(54.0f * m.scale)), 28, 96), f2 = std::clamp(static_cast<int>(std::round(15.0f * m.scale)), 12, 26);
    const float left = std::round(m.sw * 0.06f), y = m.sh * 0.76f;
    DrawCrispText(DmCityLabel(static_cast<DmCity>(c)), static_cast<int>(left), static_cast<int>(y - static_cast<float>(f1) - 16.0f * m.scale), f1, WHITE, BLACK, 2);
    const Rectangle bar{ left, std::round(y), std::round(m.sw * 0.88f), std::max(4.0f, std::round(6.0f * m.scale)) };
    DrawRectangleRec(bar, Fade(WHITE, 0.16f));
    DrawRectangleRec({ bar.x, bar.y, bar.width * done, bar.height }, k.window);
    const float glow = 0.35f + 0.25f * std::sin(t * 5.0f);
    DrawRectangleRec({ bar.x + bar.width * done - 3.0f * m.scale, bar.y - 2.0f * m.scale, 6.0f * m.scale, bar.height + 4.0f * m.scale }, Fade(WHITE, glow));
    char pct[16];
    std::snprintf(pct, sizeof(pct), "%d %%", static_cast<int>(std::round(done * 100.0f)));
    DrawCrispText(step, static_cast<int>(left), static_cast<int>(y + 18.0f * m.scale), f2, WHITE, BLACK, 1);
    DrawCrispText(pct, static_cast<int>(bar.x + bar.width) - UiMeasureText(pct, f2), static_cast<int>(y + 18.0f * m.scale), f2, WHITE, BLACK, 1);
    DrawCrispText(kTips[static_cast<size_t>(loadingTip) % (sizeof(kTips) / sizeof(kTips[0]))], static_cast<int>(left), static_cast<int>(y + 48.0f * m.scale), f2, kUi.textSecondary, BLACK, 1);
    if (canLeave) DrawCrispText("Echap : retour au menu", static_cast<int>(left), static_cast<int>(y + 78.0f * m.scale), f2, kUi.textMuted, BLACK, 1);
}

void HudAndMenus::DrawCityLoading(int city, const char* step, float progress, float alpha) const {
    if (alpha <= 0.0f) return;
    const UiMetrics m = ComputeUiMetrics();
    const float done = std::clamp(progress, 0.0f, 1.0f), w = std::round(350.0f * m.scale), x = m.sw - w - m.pad, y = m.sh - std::round(24.0f * m.scale);
    const int   f = std::clamp(static_cast<int>(std::round(12.0f * m.scale)), 10, 18);
    const Color c = SkylineOf(city).window;
    char txt[96], pct[16];
    std::snprintf(txt, sizeof(txt), "%s : %s", DmCityLabel(static_cast<DmCity>(std::clamp(city, 0, 2))), done >= 1.0f ? "pret" : step);
    std::snprintf(pct, sizeof(pct), "%d %%", static_cast<int>(done * 100.0f));
    DrawRectangleRounded({ x - 10.0f, y - 6.0f, w + 20.0f, 25.0f * m.scale }, 0.3f, 5, WithAlpha(Color{ 5, 7, 16, 215 }, alpha));
    DrawTextFitted(txt, static_cast<int>(x), static_cast<int>(y - 2.0f), static_cast<int>(w * 0.84f), f, 9, WHITE, false, 1, alpha);
    DrawTextRightFitted(pct, static_cast<int>(x + w), static_cast<int>(y - 2.0f), 60, f, 9, c, false, 1, alpha);
    const Rectangle bar{ x, y + 13.0f * m.scale, w, std::max(3.0f, std::round(3.0f * m.scale)) };
    DrawRectangleRec(bar, WithAlpha(Color{ 255, 255, 255, 44 }, alpha));
    DrawRectangleRec({ bar.x, bar.y, bar.width * done, bar.height }, WithAlpha(c, alpha));
}

// Alone on the screen, while the game starts
void HudAndMenus::DrawUpdateScreen(const std::string& title, const std::string& detail, float progress) const {
    const UiMetrics m = ComputeUiMetrics();
    const int f1 = std::clamp(static_cast<int>(std::round(30.0f * m.scale)), 20, 48), f2 = std::clamp(static_cast<int>(std::round(15.0f * m.scale)), 12, 24);
    const float cx = m.sw * 0.5f, cy = m.sh * 0.5f;
    DrawCrispText(title.c_str(), static_cast<int>(cx) - UiMeasureText(title.c_str(), f1) / 2, static_cast<int>(cy - 60.0f * m.scale), f1, WHITE, BLACK, 2);
    DrawCrispText(detail.c_str(), static_cast<int>(cx) - UiMeasureText(detail.c_str(), f2) / 2, static_cast<int>(cy + 34.0f * m.scale), f2, kUi.textSecondary, BLACK, 1);
    if (progress < 0.0f) return;
    const Rectangle bar{ std::round(cx - 220.0f * m.scale), std::round(cy), std::round(440.0f * m.scale), std::round(12.0f * m.scale) };
    DrawRectangleRec(bar, kUi.bgPanel);
    DrawRectangleRec({ bar.x, bar.y, bar.width * std::clamp(progress, 0.0f, 1.0f), bar.height }, kUi.info);
    DrawRectangleLinesEx(bar, 1.0f, kUi.borderSubtle);
}

void HudAndMenus::SyncInputsFromSettings(const Settings& s) {
    if (s.lastLanIp[0] != '\0') {
        lanIpInput_ = s.lastLanIp;
    }
}

void HudAndMenus::DrawQuickChatFeed(const NetSession& net, bool inLobby, float bottomY) const {
    if (inLobby) return;
    const auto& msgs = net.GetChatMessages();
    if (msgs.empty()) return;

    const UiMetrics m = ComputeUiMetrics();
    const float sc = m.scale;
    const float baseX = m.pad;
    float y = (bottomY > 0.0f) ? bottomY : (m.sh - std::round(62.0f * sc));
    int f = std::clamp(static_cast<int>(std::round(13.5f * sc)), 12, 16);

    for (int i = static_cast<int>(msgs.size()) - 1; i >= 0; --i) {
        const auto& msg = msgs[static_cast<size_t>(i)];
        float alpha = std::clamp(msg.timer / 0.7f, 0.0f, 1.0f);
        char line[96];
        std::snprintf(line, sizeof(line), "%s : %s", msg.senderName, NetSession::QuickChatText(msg.msgId));
        int tw = UiMeasureText(line, f);
        float bw = static_cast<float>(tw) + std::round(24.0f * sc);
        float bh = std::round(24.0f * sc);
        DrawGlassCard({ baseX, y - bh, bw, bh }, 0.26f, kUi.bgPanel,
                      Color{ kUi.emerald.r, kUi.emerald.g, kUi.emerald.b, 150 },
                      kUi.emerald, false, alpha, false);
        DrawCrispText(line, static_cast<int>(baseX + std::round(10.0f * sc)),
                      static_cast<int>(y - bh + (bh - static_cast<float>(f)) * 0.5f),
                      f, WithAlpha(kUi.textPrimary, alpha), WithAlpha(BLACK, alpha), 1);
        y -= (bh + 5.0f);
    }
}

float HudAndMenus::DrawRearviewMirror(const Texture2D* mirrorTex) const {
    if (!mirrorTex || mirrorTex->id == 0) return 0.0f;

    const UiMetrics m = ComputeUiMetrics();
    float aspect = static_cast<float>(mirrorTex->width) / std::max(1.0f, static_cast<float>(mirrorTex->height));
    float mirrorH = std::clamp(m.sh * 0.118f, 74.0f, 122.0f);
    float mirrorW = std::min(mirrorH * aspect, m.sw * 0.34f);
    mirrorH = mirrorW / aspect;

    float mx = (m.sw - mirrorW) * 0.5f;
    float my = 10.0f;
    float bezel = 5.0f;

    DrawRectangle(static_cast<int>(m.sw * 0.5f - 9), 0, 18, static_cast<int>(my + 2), Color{ 16, 20, 28, 240 });
    Rectangle outer{ mx - bezel, my - bezel, mirrorW + bezel * 2.0f, mirrorH + bezel * 2.0f };
    DrawRectangleRounded({ outer.x + 2.0f, outer.y + 4.0f, outer.width, outer.height }, 0.14f, 6, kUi.shadow);
    DrawRectangleRounded(outer, 0.14f, 6, Color{ 14, 19, 28, 242 });

    Rectangle src{ 0.0f, 0.0f, -static_cast<float>(mirrorTex->width), -static_cast<float>(mirrorTex->height) };
    Rectangle dst{ mx, my, mirrorW, mirrorH };
    DrawTexturePro(*mirrorTex, src, dst, { 0.0f, 0.0f }, 0.0f, WHITE);

    DrawRectangleGradientV(static_cast<int>(mx), static_cast<int>(my),
                           static_cast<int>(mirrorW), static_cast<int>(mirrorH * 0.22f),
                           Color{ 255, 255, 255, 24 }, Color{ 255, 255, 255, 0 });
    DrawRectangleLinesEx(dst, 1.2f, Color{ 185, 204, 228, 155 });
    DrawRectangleRoundedLinesEx(outer, 0.14f, 6, 1.6f, kUi.borderBright);

    return my + mirrorH + bezel;
}

// ============================================================================
// Main Menu & Options
// ============================================================================

MenuAction HudAndMenus::UpdateMainMenu(const ControlInput& input, Settings& s, bool& outClickSfx) {
    outClickSfx = false;
    const MainMenuLayout L = ComputeMainMenuLayout();
    const Vector2 mp       = GetMousePosition();
    const bool mouseMoved  = (Vector2LengthSqr(GetMouseDelta()) > 0.25f);
    const bool mouseClick  = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool mouseDown   = IsMouseButtonDown(MOUSE_BUTTON_LEFT);

    // Sub-page: OPTIONS (Tab 0 = Graphismes & Systeme, Tab 1 = Audio & Musique, Tab 2 = Controles)
    if (inOptionsMenu_) {
        if (rebindingRow_ >= 0) {
            if (IsKeyPressed(KEY_ESCAPE)) {
                rebindingRow_ = -1;
                outClickSfx = true;
                return MenuAction::None;
            }
            const int code = PressedBindingCode(bindColumn_);
            if (code == 0) return MenuAction::None;
            outClickSfx = true;
            if (!IsBindable(bindColumn_, code)) {
                bindNote_ = BindingLabel(code) + " est reservee : choisissez une autre touche.";
                return MenuAction::None;
            }
            const int action = rebindingRow_ - CtrlFirstBind;
            const int other  = AssignBinding(s, action, bindColumn_, code);
            bindNote_ = std::string(kActions[action].label) + " : " + BindingLabel(code) + ".";
            if (other >= 0) bindNote_ += "  Touche echangee avec \"" + std::string(kActions[other].label) + "\".";
            rebindingRow_ = -1;
            return MenuAction::SettingsChanged;
        }
        // Active mouse slider dragging (smooth continuous adjustment)
        if (draggingSlider_ >= 0 && mouseDown) {
            auto dragFrac = [&](Rectangle sr) {
                return std::clamp((mp.x - sr.x) / std::max(1.0f, sr.width), 0.0f, 1.0f);
            };
            if (optionsTab_ == 1 && draggingSlider_ == AudSfxVolume) {
                int v = static_cast<int>(std::round(dragFrac(OptSliderRect(L, AudSfxVolume, 1)) * 20.0f)) * 5;
                if (v != s.masterVolume) {
                    s.masterVolume = std::clamp(v, 0, 100);
                    s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                    return MenuAction::SettingsChanged;
                }
                return MenuAction::None;
            }
            if (optionsTab_ == 1 && draggingSlider_ == AudMusicVolume) {
                int v = static_cast<int>(std::round(dragFrac(OptSliderRect(L, AudMusicVolume, 1)) * 20.0f)) * 5;
                if (v != s.musicVolume) {
                    s.musicVolume = std::clamp(v, 0, 100);
                    s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                    return MenuAction::SettingsChanged;
                }
                return MenuAction::None;
            }
            if (optionsTab_ == 2 && draggingSlider_ == CtrlKbSens) {
                float f = dragFrac(OptSliderRect(L, CtrlKbSens, 2));
                float raw = kControls.kbSteerSensMin + f * (kControls.kbSteerSensMax - kControls.kbSteerSensMin);
                float snapped = std::clamp(std::round(raw * 10.0f) / 10.0f, kControls.kbSteerSensMin, kControls.kbSteerSensMax);
                if (std::fabs(snapped - s.kbSteerSensitivity) > 0.001f) {
                    s.kbSteerSensitivity = snapped;
                    return MenuAction::SettingsChanged;
                }
                return MenuAction::None;
            }
            if (optionsTab_ == 2 && draggingSlider_ == CtrlGpSens) {
                float f = dragFrac(OptSliderRect(L, CtrlGpSens, 2));
                float raw = kControls.gpSteerSensMin + f * (kControls.gpSteerSensMax - kControls.gpSteerSensMin);
                float snapped = std::clamp(std::round(raw * 10.0f) / 10.0f, kControls.gpSteerSensMin, kControls.gpSteerSensMax);
                if (std::fabs(snapped - s.gpSteerSensitivity) > 0.001f) {
                    s.gpSteerSensitivity = snapped;
                    return MenuAction::SettingsChanged;
                }
                return MenuAction::None;
            }
            if (optionsTab_ == 2 && draggingSlider_ == CtrlGpDeadzone) {
                float f = dragFrac(OptSliderRect(L, CtrlGpDeadzone, 2));
                float raw = kControls.gpDeadzoneMin + f * (kControls.gpDeadzoneMax - kControls.gpDeadzoneMin);
                float snapped = std::clamp(std::round(raw * 50.0f) / 50.0f, kControls.gpDeadzoneMin, kControls.gpDeadzoneMax);
                if (std::fabs(snapped - s.gpStickDeadzone) > 0.001f) {
                    s.gpStickDeadzone = snapped;
                    return MenuAction::SettingsChanged;
                }
                return MenuAction::None;
            }
        }

        // Tab switch via Tab key or clicking tab header
        if (IsKeyPressed(KEY_TAB)) {
            static constexpr int kNext[5] = { 3, 4, 0, 1, 2 };
            optionsTab_ = kNext[optionsTab_];
            optionsIdx_ = 0;
            voiceIdx_   = 0;
            voiceDrag_  = -1;
            draggingSlider_ = -1;
            outClickSfx = true;
            return MenuAction::None;
        }
        if (mouseClick) {
            for (int t = 0; t < 5; ++t) {
                if (CheckCollisionPointRec(mp, OptTabRect(L, t))) {
                    if (optionsTab_ != t) {
                        optionsTab_ = t;
                        optionsIdx_ = 0;
                        draggingSlider_ = -1;
                        outClickSfx = true;
                    }
                    return MenuAction::None;
                }
            }
            // Clickable [PISTE SUIVANTE] button on the Audio player card
            if (optionsTab_ == 1 && CheckCollisionPointRec(mp, OptMusicNextBtnRect(L))) {
                outClickSfx = true;
                return MenuAction::NextMusicTrack;
            }
        }

        if (input.menuBack) {
            inOptionsMenu_ = false;
            draggingSlider_ = -1;
            overlayFade_ = 0.0f;
            outClickSfx = true;
            return MenuAction::None;
        }

        if (optionsTab_ == 4) {
            bool leave = false;
            const MenuAction act = UpdateVoicePage(VoiceTabArea(L), input, s, nullptr, outClickSfx, leave);
            if (leave) inOptionsMenu_ = false;
            return act;
        }

        const int rowCount = OptRowCount(optionsTab_);
        if (input.menuUp) {
            optionsIdx_ = (optionsIdx_ - 1 + rowCount) % rowCount;
            outClickSfx = true;
        }
        if (input.menuDown) {
            optionsIdx_ = (optionsIdx_ + 1) % rowCount;
            outClickSfx = true;
        }

        int delta = 0;
        if (input.menuLeft)  delta = -1;
        if (input.menuRight) delta =  1;
        bool confirm = input.menuConfirm;

        for (int i = 0; i < rowCount; ++i) {
            Rectangle rr = OptRowRect(L, i, optionsTab_);
            if (!CheckCollisionPointRec(mp, rr)) continue;
            if (mouseMoved && optionsIdx_ != i) optionsIdx_ = i;
            if (optionsTab_ == 2 && (mouseMoved || mouseClick)) {
                for (int c = 0; c < 3; ++c) if (CheckCollisionPointRec(mp, BindCellRect(L, i, c))) bindColumn_ = c;
            }
            if (mouseClick) {
                optionsIdx_ = i;
                const bool isSliderRow = (optionsTab_ == 1 && (i == AudSfxVolume || i == AudMusicVolume))
                                      || (optionsTab_ == 2 && i <= CtrlGpDeadzone);
                if (isSliderRow) {
                    Rectangle sr = OptSliderRect(L, i, optionsTab_);
                    Rectangle hitSr{ sr.x - 8.0f, sr.y - 2.0f, sr.width + 16.0f, sr.height + 4.0f };
                    if (CheckCollisionPointRec(mp, hitSr)) {
                        draggingSlider_ = i;
                        float f = std::clamp((mp.x - sr.x) / std::max(1.0f, sr.width), 0.0f, 1.0f);
                        outClickSfx = true;
                        if (optionsTab_ == 1 && i == AudSfxVolume) {
                            s.masterVolume = std::clamp(static_cast<int>(std::round(f * 20.0f)) * 5, 0, 100);
                            s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                            return MenuAction::SettingsChanged;
                        }
                        if (optionsTab_ == 1 && i == AudMusicVolume) {
                            s.musicVolume = std::clamp(static_cast<int>(std::round(f * 20.0f)) * 5, 0, 100);
                            s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                            return MenuAction::SettingsChanged;
                        }
                        if (optionsTab_ == 2 && i == CtrlKbSens) {
                            float raw = kControls.kbSteerSensMin + f * (kControls.kbSteerSensMax - kControls.kbSteerSensMin);
                            s.kbSteerSensitivity = std::clamp(std::round(raw * 10.0f) / 10.0f, kControls.kbSteerSensMin, kControls.kbSteerSensMax);
                            return MenuAction::SettingsChanged;
                        }
                        if (optionsTab_ == 2 && i == CtrlGpSens) {
                            float raw = kControls.gpSteerSensMin + f * (kControls.gpSteerSensMax - kControls.gpSteerSensMin);
                            s.gpSteerSensitivity = std::clamp(std::round(raw * 10.0f) / 10.0f, kControls.gpSteerSensMin, kControls.gpSteerSensMax);
                            return MenuAction::SettingsChanged;
                        }
                        if (optionsTab_ == 2 && i == CtrlGpDeadzone) {
                            float raw = kControls.gpDeadzoneMin + f * (kControls.gpDeadzoneMax - kControls.gpDeadzoneMin);
                            s.gpStickDeadzone = std::clamp(std::round(raw * 50.0f) / 50.0f, kControls.gpDeadzoneMin, kControls.gpDeadzoneMax);
                            return MenuAction::SettingsChanged;
                        }
                    }
                }
                bool unused = false;
                const bool isArrowRow = ((optionsTab_ == 0 || optionsTab_ == 3) && !OptionIsOn(s, OptionAt(optionsTab_, i), unused)
                                          && OptionAt(optionsTab_, i) != OptBack && OptionAt(optionsTab_, i) != OptMeasure && OptionAt(optionsTab_, i) != OptBenchmark)
                                     || (optionsTab_ == 1 && (i == AudMusicMode || i == AudMusicTrack));
                if (isArrowRow && CheckCollisionPointRec(mp, OptArrowRect(L, i, false, optionsTab_))) {
                    delta = -1;
                } else if (isArrowRow && CheckCollisionPointRec(mp, OptArrowRect(L, i, true, optionsTab_))) {
                    delta = +1;
                } else {
                    confirm = true;
                }
                outClickSfx = true;
            }
            break;
        }

        if (optionsTab_ == 2) {
            if (confirm) {
                if (optionsIdx_ == CtrlBack) {
                    inOptionsMenu_ = false;
                    outClickSfx = true;
                    return MenuAction::None;
                }
                if (optionsIdx_ == CtrlResetDefaults) {
                    ResetControlsToDefaults(s);
                    bindNote_ = "Toutes les touches d'origine sont retablies.";
                    outClickSfx = true;
                    return MenuAction::SettingsChanged;
                }
                if (optionsIdx_ >= CtrlFirstBind && optionsIdx_ < CtrlResetDefaults) {
                    outClickSfx = true;
                    if (bindColumn_ == 2 && !IsGamepadAvailable(0)) {
                        bindNote_ = "Aucune manette branchee.";
                        return MenuAction::None;
                    }
                    rebindingRow_ = optionsIdx_;
                    bindNote_.clear();
                    return MenuAction::None;
                }
                if (delta == 0) delta = 1;
            }
            if (optionsIdx_ >= CtrlFirstBind && optionsIdx_ < CtrlResetDefaults) {
                if (delta != 0) { bindColumn_ = (bindColumn_ + delta + 3) % 3; outClickSfx = true; }
                if (IsKeyPressed(KEY_DELETE)) {
                    s.binds[optionsIdx_ - CtrlFirstBind].Slot(bindColumn_) = 0;
                    outClickSfx = true;
                    return MenuAction::SettingsChanged;
                }
                return MenuAction::None;
            }
            if (delta != 0) {
                if (optionsIdx_ == CtrlKbSens) {
                    s.kbSteerSensitivity = std::clamp(
                        std::round((s.kbSteerSensitivity + delta * kControls.kbSteerSensStep) * 10.0f) / 10.0f,
                        kControls.kbSteerSensMin, kControls.kbSteerSensMax);
                    outClickSfx = true;
                    return MenuAction::SettingsChanged;
                }
                if (optionsIdx_ == CtrlGpSens) {
                    s.gpSteerSensitivity = std::clamp(
                        std::round((s.gpSteerSensitivity + delta * kControls.gpSteerSensStep) * 10.0f) / 10.0f,
                        kControls.gpSteerSensMin, kControls.gpSteerSensMax);
                    outClickSfx = true;
                    return MenuAction::SettingsChanged;
                }
                if (optionsIdx_ == CtrlGpDeadzone) {
                    s.gpStickDeadzone = std::clamp(
                        std::round((s.gpStickDeadzone + delta * kControls.gpDeadzoneStep) * 100.0f) / 100.0f,
                        kControls.gpDeadzoneMin, kControls.gpDeadzoneMax);
                    outClickSfx = true;
                    return MenuAction::SettingsChanged;
                }
                if (optionsIdx_ == CtrlBack && delta < 0) {
                    inOptionsMenu_ = false;
                    outClickSfx = true;
                }
            }
            return MenuAction::None;
        }

        if (optionsTab_ == 1) {
            if (delta == 0 && confirm) {
                if (optionsIdx_ == AudBack) {
                    inOptionsMenu_ = false;
                    outClickSfx = true;
                    return MenuAction::None;
                }
                delta = 1;
            }
            if (delta != 0) {
                if (optionsIdx_ == AudBack) {
                    if (delta < 0) {
                        inOptionsMenu_ = false;
                        outClickSfx = true;
                    }
                    return MenuAction::None;
                }
                outClickSfx = true;
                switch (optionsIdx_) {
                    case AudSfxVolume:
                        if (delta < 0) s.masterVolume = std::max(0, s.masterVolume - 10);
                        else { s.muted = false; s.masterVolume = std::min(100, s.masterVolume + 10); }
                        s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                        return MenuAction::SettingsChanged;
                    case AudMusicVolume:
                        if (delta < 0) s.musicVolume = std::max(0, s.musicVolume - 5);
                        else { s.muted = false; s.musicVolume = std::min(100, s.musicVolume + 5); }
                        s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                        return MenuAction::SettingsChanged;
                    case AudMusicMode: {
                        int nm = (static_cast<int>(s.musicMode) + delta + kMusicModeCount) % kMusicModeCount;
                        s.musicMode = static_cast<MusicMode>(nm);
                        return MenuAction::SettingsChanged;
                    }
                    case AudMusicTrack:
                        s.musicTrackIndex = (s.musicTrackIndex + delta + kMusicTrackCount) % kMusicTrackCount;
                        return MenuAction::SettingsChanged;
                    default:
                        break;
                }
            }
            return MenuAction::None;
        }

        // Graphismes and Affichage
        const int id = OptionAt(optionsTab_, optionsIdx_);
        if (id == OptBack) {
            if (confirm || delta < 0) { inOptionsMenu_ = false; outClickSfx = true; }
            return MenuAction::None;
        }
        if (delta == 0 && confirm) delta = 1;
        if (delta == 0) return MenuAction::None;
        outClickSfx = true;
        return ChangeOption(s, id, delta);
    }
    if (input.menuUp)   { mainIdx_ = (mainIdx_ - 1 + RowCountAll) % RowCountAll; outClickSfx = true; }
    if (input.menuDown) { mainIdx_ = (mainIdx_ + 1) % RowCountAll; outClickSfx = true; }
    bool confirm = input.menuConfirm;
    for (int i = 0; i < RowCountAll; ++i) {
        if (!CheckCollisionPointRec(mp, i == RowPilot ? PilotCardRect(L) : MainRowRect(L, i))) continue;
        if (mouseMoved) mainIdx_ = i;
        if (mouseClick) { mainIdx_ = i; confirm = true; }
        break;
    }
    if (!confirm) return MenuAction::None;
    switch (mainIdx_) {
        case RowStart:
            return MenuAction::OpenDeathmatch;
        case RowMulti:
            if (kMultiplayerEnabled) return MenuAction::OpenMultiplayer;
            outClickSfx = true;
            return MenuAction::None;
        case RowOptions:
            inOptionsMenu_ = true;
            optionsIdx_    = 0;
            overlayFade_   = 0.0f;
            outClickSfx    = true;
            return MenuAction::None;
        case RowPilot:
            return MenuAction::OpenGarage;
        case RowQuit:
            return MenuAction::QuitApp;
        default:
            return MenuAction::None;
    }
}

void HudAndMenus::DrawMainMenu(const Settings& s, const PlayerProfile& profile) const {
    const MainMenuLayout L = ComputeMainMenuLayout();
    const float sw = L.m.sw, sh = L.m.sh, sc = L.m.scale;
    const Vector2 mouse = GetMousePosition();
    const Color accent{ 255, 54, 156, 255 };
    const Color cyan{ 52, 232, 255, 255 };

    // Darkens the left side only
    DrawRectangleGradientH(0, 0, static_cast<int>(sw * 0.62f), static_cast<int>(sh), Color{ 4, 5, 14, 205 }, Color{ 4, 5, 14, 0 });

    const int titleF = std::clamp(static_cast<int>(std::round(50.0f * sc)), 30, 70);
    const int titleX = static_cast<int>(L.leftPanelX + 2.0f), titleY = static_cast<int>(std::round(16.0f * sc));
    DrawCrispText("APEX", titleX, titleY, titleF, WHITE, BLACK, 3);
    DrawCrispText("DEATHMATCH", titleX + UiMeasureText("APEX ", titleF), titleY, titleF, accent, BLACK, 3);
    DrawTextFitted("Combat automobile en ville destructible", titleX + 2, titleY + SnapPixelFont(titleF) + 4,
                   static_cast<int>(sw * 0.5f), std::clamp(static_cast<int>(std::round(14.0f * sc)), 11, 18), 10, kUi.textSecondary, true, 1);
    char ver[40];
    std::snprintf(ver, sizeof(ver), "v%s", GameVersionText());
    DrawTextRightFitted(ver, static_cast<int>(sw - L.m.pad), static_cast<int>(L.m.pad), 120, 12, 10, kUi.textMuted, true, 1);

    if (inOptionsMenu_) {
        DrawGlassCard({ L.leftPanelX, L.leftPanelY, L.leftPanelW, L.leftPanelH },
                      0.04f, kUi.bgDeep, kUi.borderSubtle, accent, true, 1.0f, true);
        const float fade = overlayFade_;
        const char* tabLabels[5] = { "GRAPHISMES", "AUDIO", "CONTROLES", "AFFICHAGE", "VOIX" };
        for (int t = 0; t < 5; ++t) {
            Rectangle tr = OptTabRect(L, t);
            bool active = (optionsTab_ == t);
            bool hov = CheckCollisionPointRec(mouse, tr);
            Color tabAccent = (t == 4) ? kUi.emerald : (t == 1) ? kUi.magenta : ((t == 2) ? kUi.gold : kUi.info);
            Color bg = active ? Color{ tabAccent.r, tabAccent.g, tabAccent.b, 54 }
                     : (hov ? kUi.bgRowHover : kUi.bgRow);
            DrawRectangleRounded(tr, 0.24f, 6, WithAlpha(bg, fade));
            DrawRectangleRoundedLinesEx(tr, 0.24f, 6, active ? 1.5f : 1.0f,
                                        WithAlpha(active ? tabAccent : kUi.borderSubtle, fade));
            int tf = FitFontSize(tabLabels[t], static_cast<int>(tr.width - 12.0f),
                                 std::clamp(static_cast<int>(std::round(13.0f * sc)), 10, 16), 9);
            int tw = UiMeasureText(tabLabels[t], tf);
            UiDrawText(tabLabels[t],
                     static_cast<int>(tr.x + (tr.width - static_cast<float>(tw)) * 0.5f),
                     static_cast<int>(tr.y + (tr.height - static_cast<float>(tf)) * 0.5f),
                     tf, WithAlpha(active ? WHITE : kUi.textSecondary, fade));
        }

        // Animated sliding underline beneath the active Options tab
        {
            Rectangle t0 = OptTabRect(L, 0);
            Rectangle t1 = OptTabRect(L, 3); // Second place
            float step = t1.x - t0.x;
            float ux = t0.x + tabAnim_ * step;
            Color ac = (optionsTab_ == 4) ? kUi.emerald : (optionsTab_ == 1) ? kUi.magenta : ((optionsTab_ == 2) ? kUi.gold : kUi.info);
            DrawRectangleRounded({ ux + 8.0f, t0.y + t0.height - 3.0f, t0.width - 16.0f, 3.0f }, 0.5f, 4, WithAlpha(ac, fade));
        }

        auto drawOptSec = [&](int beforeRow, const char* label, Color secCol) {
            float hy = OptRowY(L, beforeRow, optionsTab_) - L.headerH + 3.0f;
            DrawSectionHeader(L.rowX + 2.0f, hy, L.rowW - 4.0f, label, secCol, sc, fade);
        };

        auto drawOptRowBase = [&](int row, int tab, bool sel, Color hlAccent) -> Rectangle {
            Rectangle r = OptRowRect(L, row, tab);
            bool hov = CheckCollisionPointRec(mouse, r);
            Color bg = sel ? Color{ hlAccent.r, hlAccent.g, hlAccent.b, 52 }
                     : (hov ? kUi.bgRowHover : kUi.bgRow);
            DrawRectangleRounded(r, 0.22f, 5, WithAlpha(bg, fade));
            if (sel) {
                DrawRectangleRoundedLinesEx(r, 0.22f, 5, 1.3f, WithAlpha(hlAccent, fade));
                DrawRectangleRounded({ r.x, r.y + 3.0f, 3.5f, r.height - 6.0f }, 0.5f, 4, WithAlpha(hlAccent, fade));
            }
            return r;
        };

        const int lblMaxFont = std::clamp(static_cast<int>(std::round(15.0f * sc)), 12, 19);

        if (optionsTab_ == 2) {
            // CONTROLES TAB (Interactive Sliders + KeyCaps)
            drawOptSec(CtrlKbSens,     "SENSIBILITE & ZONE MORTE", kUi.info);
            drawOptSec(CtrlFirstBind,  "TOUCHES", kUi.gold);
            static const char* kColumns[3] = { "CLAVIER / SOURIS", "2e TOUCHE", "MANETTE" };
            for (int c = 0; c < 3; ++c) {
                const Rectangle cell = BindCellRect(L, CtrlFirstBind, c);
                const int f = FitFontSize(kColumns[c], static_cast<int>(cell.width), 11, 8);
                UiDrawText(kColumns[c], static_cast<int>(cell.x + (cell.width - static_cast<float>(UiMeasureText(kColumns[c], f))) * 0.5f),
                           static_cast<int>(cell.y - 15.0f), f, WithAlpha(kUi.textSecondary, fade));
            }

            static const char* kSliders[3] = { "Sensibilite clavier", "Sensibilite manette", "Zone morte manette" };
            for (int i = 0; i < CtrlCount; ++i) {
                const bool sel = (i == optionsIdx_);
                const bool rebinding = (rebindingRow_ == i);
                Color ac = rebinding ? kUi.warning
                         : (i == CtrlResetDefaults) ? Color{ 232, 122, 46, 255 }
                         : (i == CtrlBack) ? kUi.danger : kUi.info;
                Rectangle r = drawOptRowBase(i, 2, sel || rebinding, ac);
                float cy = r.y + r.height * 0.5f;

                if (i == CtrlResetDefaults || i == CtrlBack) {
                    const char* txt = (i == CtrlBack) ? "<<  RETOUR AU MENU PRINCIPAL" : "REINITIALISER PAR DEFAUT";
                    int f = FitFontSize(txt, static_cast<int>(r.width - 24.0f), lblMaxFont, 11);
                    int tw = UiMeasureText(txt, f);
                    DrawCrispText(txt, static_cast<int>(r.x + (r.width - static_cast<float>(tw)) * 0.5f),
                                  static_cast<int>(cy - static_cast<float>(f) * 0.5f),
                                  f, WithAlpha(sel ? WHITE : ac, fade), WithAlpha(BLACK, fade), 1);
                    continue;
                }

                DrawTextFitted(i < CtrlFirstBind ? kSliders[i] : kActions[i - CtrlFirstBind].label, static_cast<int>(r.x + 12.0f),
                               static_cast<int>(cy - static_cast<float>(lblMaxFont) * 0.5f),
                               static_cast<int>(r.width * (i < CtrlFirstBind ? 0.46f : 0.36f)), lblMaxFont, 10,
                               sel ? WHITE : kUi.textPrimary, sel, 1, fade);

                if (i <= CtrlGpDeadzone) {
                    Rectangle sr = OptSliderRect(L, i, 2);
                    float frac = 0.5f;
                    char vBuf[24];
                    if (i == CtrlKbSens) {
                        frac = (s.kbSteerSensitivity - kControls.kbSteerSensMin) / (kControls.kbSteerSensMax - kControls.kbSteerSensMin);
                        std::snprintf(vBuf, sizeof(vBuf), "%.1fx", s.kbSteerSensitivity);
                    } else if (i == CtrlGpSens) {
                        frac = (s.gpSteerSensitivity - kControls.gpSteerSensMin) / (kControls.gpSteerSensMax - kControls.gpSteerSensMin);
                        std::snprintf(vBuf, sizeof(vBuf), "%.1fx", s.gpSteerSensitivity);
                    } else {
                        frac = (s.gpStickDeadzone - kControls.gpDeadzoneMin) / (kControls.gpDeadzoneMax - kControls.gpDeadzoneMin);
                        std::snprintf(vBuf, sizeof(vBuf), "%.2f", s.gpStickDeadzone);
                    }
                    bool hov = CheckCollisionPointRec(mouse, sr);
                    DrawSliderControl(sr, frac, kUi.info, sel || (draggingSlider_ == i), hov, vBuf, sc, fade);
                } else {
                    for (int c = 0; c < 3; ++c) {
                        const Rectangle cell = BindCellRect(L, i, c);
                        const bool here    = (sel && c == bindColumn_);
                        const bool waiting = (rebinding && c == bindColumn_);
                        const int  code    = s.binds[i - CtrlFirstBind].Slot(c);
                        const std::string txt = waiting ? ((static_cast<int>(uiTime_ * 6.0f) % 2) ? "APPUYEZ" : "...") : BindingLabel(code);
                        DrawRectangleRounded(cell, 0.28f, 4, WithAlpha(waiting ? Color{ 226, 134, 24, 240 } : here ? Color{ 44, 88, 152, 240 } : Color{ 24, 34, 54, 235 }, fade));
                        DrawRectangleRoundedLinesEx(cell, 0.28f, 4, 1.2f, WithAlpha(waiting ? kUi.gold : here ? kUi.info : Color{ 138, 174, 218, 110 }, fade));
                        const int f = FitFontSize(txt.c_str(), static_cast<int>(cell.width - 8.0f), std::clamp(static_cast<int>(13.0f * sc), 11, 17), 8);
                        UiDrawText(txt.c_str(), static_cast<int>(cell.x + (cell.width - static_cast<float>(UiMeasureText(txt.c_str(), f))) * 0.5f),
                                   static_cast<int>(cell.y + (cell.height - static_cast<float>(SnapPixelFont(f))) * 0.5f), f,
                                   WithAlpha(waiting ? Color{ 16, 18, 24, 255 } : code ? WHITE : kUi.textMuted, fade));
                    }
                }
            }
        } else if (optionsTab_ == 1) {
            // AUDIO & MUSIQUE TAB (Interactive Volume Sliders + Track Player Card)
            drawOptSec(AudSfxVolume,   "MOTEURS & EFFETS SONORES", kUi.info);
            drawOptSec(AudMusicVolume, "MUSIQUE PROCEDURALE (43 PISTES ORIGINALES)", kUi.magenta);

            const MusicTrackInfo& trk = GetMusicTrackInfo(s.musicTrackIndex);
            const char* audLabels[AudCount] = {
                "Volume Moteur / SFX", "Volume Musique", "Mode Musique",
                "Selection Piste", "Retour au menu principal"
            };
            for (int i = 0; i < AudCount; ++i) {
                const bool sel = (i == optionsIdx_);
                Color ac = (i == AudBack) ? kUi.danger
                         : (i >= AudMusicVolume && i <= AudMusicTrack) ? kUi.magenta : kUi.info;
                Rectangle r = drawOptRowBase(i, 1, sel, ac);
                float cy = r.y + r.height * 0.5f;

                if (i == AudBack) {
                    const char* txt = "<<  RETOUR AU MENU PRINCIPAL";
                    int f = FitFontSize(txt, static_cast<int>(r.width - 24.0f), lblMaxFont, 11);
                    int tw = UiMeasureText(txt, f);
                    DrawCrispText(txt, static_cast<int>(r.x + (r.width - static_cast<float>(tw)) * 0.5f),
                                  static_cast<int>(cy - static_cast<float>(f) * 0.5f),
                                  f, WithAlpha(sel ? WHITE : kUi.danger, fade), WithAlpha(BLACK, fade), 1);
                    continue;
                }

                DrawTextFitted(audLabels[i], static_cast<int>(r.x + 12.0f),
                               static_cast<int>(cy - static_cast<float>(lblMaxFont) * 0.5f),
                               static_cast<int>(r.width * 0.42f), lblMaxFont, 11,
                               sel ? WHITE : kUi.textPrimary, sel, 1, fade);

                if (i == AudSfxVolume || i == AudMusicVolume) {
                    Rectangle sr = OptSliderRect(L, i, 1);
                    int val = (i == AudSfxVolume) ? s.masterVolume : s.musicVolume;
                    float frac = (s.muted ? 0.0f : static_cast<float>(val) / 100.0f);
                    char vBuf[16];
                    if (s.muted || val == 0) std::snprintf(vBuf, sizeof(vBuf), "MUET");
                    else                     std::snprintf(vBuf, sizeof(vBuf), "%d%%", val);
                    DrawSliderControl(sr, frac, ac, sel || (draggingSlider_ == i), CheckCollisionPointRec(mouse, sr), vBuf, sc, fade);
                } else {
                    Rectangle al = OptArrowRect(L, i, false, 1);
                    Rectangle ar = OptArrowRect(L, i, true, 1);
                    DrawArrowPair(al, ar, sel, mouse, ac, fade);
                    char valBuf[80];
                    if (i == AudMusicMode) {
                        std::snprintf(valBuf, sizeof(valBuf), "%s", MusicModeLabel(s.musicMode));
                    } else {
                        std::snprintf(valBuf, sizeof(valBuf), "%02d/43  %s", trk.id + 1, trk.title);
                    }
                    int maxValW = static_cast<int>(al.x - (r.x + r.width * 0.42f) - 10.0f);
                    DrawTextRightFitted(valBuf, static_cast<int>(al.x - 8.0f),
                                        static_cast<int>(cy - static_cast<float>(lblMaxFont) * 0.5f),
                                        std::max(40, maxValW), lblMaxFont, 10,
                                        sel ? WHITE : kUi.gold, sel, 1, fade);
                }
            }

            // Active Music Player Card at bottom of Audio tab
            float cardY = OptRowY(L, AudBack, 1) + OptRowHeight(L, 1) + std::round(10.0f * sc);
            float cardH = std::round(64.0f * sc);
            if (cardY + cardH <= L.leftPanelY + L.leftPanelH - 4.0f) {
                DrawGlassCard({ L.rowX, cardY, L.rowW, cardH }, 0.16f, kUi.bgSubCard,
                              Color{ kUi.magenta.r, kUi.magenta.g, kUi.magenta.b, 165 },
                              kUi.magenta, false, fade, false);

                Rectangle nextBtn = OptMusicNextBtnRect(L);
                float textMaxW = nextBtn.x - (L.rowX + 16.0f) - 10.0f;
                char trkTitle[80];
                std::snprintf(trkTitle, sizeof(trkTitle), "%02d/43  -  %s", trk.id + 1, trk.title);
                DrawTextFitted(trkTitle, static_cast<int>(L.rowX + 14.0f), static_cast<int>(cardY + std::round(10.0f * sc)),
                               static_cast<int>(textMaxW), std::clamp(static_cast<int>(std::round(15.0f * sc)), 12, 19),
                               11, kUi.gold, true, 1, fade);

                char catBpm[64];
                std::snprintf(catBpm, sizeof(catBpm), "%s  |  %.0f BPM", MusicCategoryLabel(trk.category), trk.bpm);
                DrawTextFitted(catBpm, static_cast<int>(L.rowX + 14.0f), static_cast<int>(cardY + std::round(34.0f * sc)),
                               static_cast<int>(textMaxW), std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 15),
                               9, kUi.info, false, 0, fade);

                bool nHov = CheckCollisionPointRec(mouse, nextBtn);
                DrawPillBadge(nextBtn, "SUIVANTE", std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 14),
                              nHov ? kUi.magenta : Color{ 168, 42, 138, 195 },
                              nHov ? WHITE : kUi.magenta, WHITE, fade);
            }
        } else if (optionsTab_ == 4) {
            DrawVoicePage(VoiceTabArea(L), s, nullptr);
        } else {
            // GRAPHISMES and AFFICHAGE
            drawOptSec(0, optionsTab_ == 0 ? "NIVEAU" : "EN JEU", kUi.info);
            drawOptSec(7, optionsTab_ == 0 ? "STYLE & IMAGE" : "ECRAN", kUi.textSecondary);
            for (int i = 0; i < OptRowCount(optionsTab_); ++i) {
                const int  id  = OptionAt(optionsTab_, i);
                const bool sel = (i == optionsIdx_);
                const Color ac = (id == OptBack) ? kUi.danger : (id == OptLevel || id == OptMeasure || id == OptBenchmark) ? kUi.gold : kUi.info;
                const Rectangle r = drawOptRowBase(i, optionsTab_, sel, ac);
                const float cy = r.y + r.height * 0.5f;
                if (id == OptBack || id == OptMeasure || id == OptBenchmark) {
                    const char* txt = (id == OptBack) ? "<<  RETOUR AU MENU PRINCIPAL" : (id == OptBenchmark) ? "MESURER LES FPS" : "TROUVER LE NIVEAU CONSEILLE";
                    const int f = FitFontSize(txt, static_cast<int>(r.width - 24.0f), lblMaxFont, 11);
                    DrawCrispText(txt, static_cast<int>(r.x + (r.width - static_cast<float>(UiMeasureText(txt, f))) * 0.5f), static_cast<int>(cy - static_cast<float>(f) * 0.5f),
                                  f, WithAlpha(sel ? WHITE : ac, fade), WithAlpha(BLACK, fade), 1);
                    continue;
                }
                DrawTextFitted(OptionLabel(id), static_cast<int>(r.x + 12.0f), static_cast<int>(cy - static_cast<float>(lblMaxFont) * 0.5f),
                               static_cast<int>(r.width * 0.50f), lblMaxFont, 11, sel ? WHITE : kUi.textPrimary, sel, 1, fade);
                bool on = false;
                if (OptionIsOn(s, id, on)) {
                    DrawToggleSwitch(OptToggleRect(L, i, optionsTab_), on, kUi.info, CheckCollisionPointRec(mouse, r), fade);
                    continue;
                }
                const Rectangle al = OptArrowRect(L, i, false, optionsTab_);
                DrawArrowPair(al, OptArrowRect(L, i, true, optionsTab_), sel, mouse, ac, fade);
                DrawTextRightFitted(OptionValue(s, id).c_str(), static_cast<int>(al.x - 8.0f), static_cast<int>(cy - static_cast<float>(lblMaxFont) * 0.5f),
                                    std::max(40, static_cast<int>(al.x - (r.x + r.width * 0.48f) - 10.0f)), lblMaxFont, 10, sel ? WHITE : ac, sel, 1, fade);
            }
        }
    } else {
        static const char* kTitle[RowCount] = { "LANCER LE COMBAT", "MULTIJOUEUR", "OPTIONS", "QUITTER" };
        char sub[RowCount][80];
        char fmt[48];
        DmFormatText(s.dmFormat, s.dmTimeLimitSec, s.dmKillLimit, fmt, sizeof(fmt));
        std::snprintf(sub[RowStart],   sizeof(sub[0]), "%s  |  %d vehicules  |  %s", DmArchetypeLabel(s.dmVehicleArchetype), s.dmBotCount, fmt);
        std::snprintf(sub[RowMulti],   sizeof(sub[0]), "%s", kMultiplayerEnabled ? "En ligne et reseau local" : "Indisponible");
        std::snprintf(sub[RowOptions], sizeof(sub[0]), "Graphismes, audio, voix, controles");
        std::snprintf(sub[RowQuit],    sizeof(sub[0]), "Retour a Windows");

        for (int i = 0; i < RowCount; ++i) {
            const Rectangle r = MainRowRect(L, i);
            const bool sel = (i == mainIdx_);
            const bool off = (i == RowMulti && !kMultiplayerEnabled);
            const Color ac = off ? kUi.textMuted : (i == RowStart ? accent : (i == RowQuit ? kUi.danger : cyan));
            Color bg = (i == RowStart) ? Color{ 92, 14, 58, 226 } : kUi.bgPanel;
            if (sel) bg = (i == RowStart) ? Color{ 176, 24, 104, 240 } : Color{ static_cast<unsigned char>(ac.r / 5 + 10), static_cast<unsigned char>(ac.g / 5 + 10), static_cast<unsigned char>(ac.b / 5 + 10), 236 };
            if (off) bg = Color{ 20, 23, 32, 190 };
            DrawGlassCard(r, 0.14f, bg, sel ? (off ? kUi.textMuted : WHITE) : Color{ ac.r, ac.g, ac.b, 120 }, ac, false, 1.0f, true);
            const int tf = std::clamp(static_cast<int>(std::round(20.0f * sc)), 16, 30);
            const float ty = r.y + r.height * 0.5f - static_cast<float>(SnapPixelFont(tf)) * 0.5f - 8.0f * sc;
            DrawTextFitted(kTitle[i], static_cast<int>(r.x + 20.0f * sc), static_cast<int>(ty), static_cast<int>(r.width * 0.66f), tf, 14,
                           off ? kUi.textMuted : WHITE, !off, 1);
            DrawTextFitted(sub[i], static_cast<int>(r.x + 20.0f * sc), static_cast<int>(ty + static_cast<float>(SnapPixelFont(tf)) + 6.0f * sc),
                           static_cast<int>(r.width * (off ? 0.62f : 0.90f)), 12, 10, off ? Color{ 110, 120, 140, 200 } : kUi.textSecondary);
            if (off) {
                const float pw = std::round(96.0f * sc), ph = std::round(24.0f * sc);
                DrawPillBadge({ r.x + r.width - pw - 14.0f * sc, r.y + (r.height - ph) * 0.5f, pw, ph }, "BIENTOT", 12,
                              Color{ 34, 40, 56, 230 }, kUi.textMuted, kUi.textSecondary);
            }
        }

        // Pilot card: level, rank and career
        const int level = GetDriverLevel(profile.xp);
        const int lo = GetXpForLevel(level), hi = std::max(lo + 1, GetXpForLevel(level + 1));
        const Rectangle card = PilotCardRect(L);
        const float py = card.y;
        const bool cardSel = mainIdx_ == RowPilot, top = level >= kDriverLevelMax;
        DrawGlassCard(card, 0.10f, cardSel ? Color{ 62, 50, 22, 236 } : kUi.bgPanel, cardSel ? WHITE : Color{ kUi.gold.r, kUi.gold.g, kUi.gold.b, 120 }, kUi.gold, false, 1.0f, true);
        const uint64_t fresh = GetNewPerks(profile);
        int freshCount = 0;
        for (int i = 0; i < GetPerkTableSize(); ++i) freshCount += static_cast<int>((fresh >> i) & 1u);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s  -  NIVEAU %d", s.playerName, level);
        DrawTextFitted(buf, static_cast<int>(L.rowX + 20.0f * sc), static_cast<int>(py + 12.0f * sc), static_cast<int>(L.rowW * 0.55f), 16, 11, WHITE, true, 1);
        DrawTextRightFitted(GetDriverRankTitle(level), static_cast<int>(L.rowX + L.rowW - 14.0f * sc), static_cast<int>(py + 13.0f * sc),
                            static_cast<int>(L.rowW * 0.38f), 14, 10, kUi.gold, true, 1);
        DrawSegmentedStatBar({ L.rowX + 20.0f * sc, py + 38.0f * sc, L.rowW - 34.0f * sc, 8.0f * sc },
                             top ? 1.0f : static_cast<float>(profile.xp - lo) / static_cast<float>(hi - lo), 24, kUi.gold);
        if (top) std::snprintf(buf, sizeof(buf), "%d victoires   |   %d kills   |   niveau maximum", profile.wins, profile.kills);
        else     std::snprintf(buf, sizeof(buf), "%d victoires   |   %d kills   |   %d / %d XP", profile.wins, profile.kills, profile.xp - lo, hi - lo);
        const float badgeW = std::round(150.0f * sc), badgeH = std::round(22.0f * sc);
        DrawTextFitted(buf, static_cast<int>(L.rowX + 20.0f * sc), static_cast<int>(py + 58.0f * sc), static_cast<int>(L.rowW - badgeW - 44.0f * sc), 12, 10, kUi.textSecondary);
        char badge[40];
        std::snprintf(badge, sizeof(badge), freshCount > 1 ? "GARAGE : %d NOUVEAUTES" : (freshCount == 1 ? "GARAGE : %d NOUVEAUTE" : "GARAGE  >>"), freshCount);
        DrawPillBadge({ L.rowX + L.rowW - badgeW - 12.0f * sc, py + 53.0f * sc, badgeW, badgeH }, badge, 12, freshCount ? Color{ 150, 104, 16, 240 } : Color{ 34, 40, 56, 230 }, kUi.gold, WHITE);
    }

    // Contextual help bar + Navigation footer
    DrawRectangle(0, static_cast<int>(L.descY), static_cast<int>(sw), static_cast<int>(L.descH), Color{ 9, 14, 24, 218 });
    DrawRectangle(0, static_cast<int>(L.descY), 4, static_cast<int>(L.descH), accent);
    const char* help = !inOptionsMenu_ ? MainRowHelp(mainIdx_)
        : (rebindingRow_ >= 0 && bindNote_.empty()) ? (bindColumn_ == 2 ? "Appuyez sur le bouton de manette voulu (Echap pour annuler)."
                                                                       : "Appuyez sur la touche ou le bouton de souris voulu (Echap pour annuler).")
        : (optionsTab_ == 4) ? "Parler aux autres joueurs, en ligne seulement." : (optionsTab_ == 2 && !bindNote_.empty()) ? bindNote_.c_str() : OptRowHelp(optionsIdx_, optionsTab_);
    DrawTextFitted(help, static_cast<int>(L.leftPanelX + 6.0f), static_cast<int>(L.descY + (L.descH - 13.0f) * 0.5f),
                   static_cast<int>(sw - 44.0f), std::clamp(static_cast<int>(std::round(13.0f * sc)), 11, 16),
                   10, kUi.textPrimary);

    DrawRectangle(0, static_cast<int>(sh - L.bottomBarH), static_cast<int>(sw), static_cast<int>(L.bottomBarH), Color{ 7, 11, 19, 232 });
    DrawLineEx({ 0.0f, sh - L.bottomBarH }, { sw, sh - L.bottomBarH }, 1.0f, kUi.borderSubtle);
    const char* navBuf = inOptionsMenu_
        ? "Fleches / Souris : Regler & Glisser  |  Tab / Clic : Onglets  |  Echap : Retour"
        : "Fleches / Souris : Naviguer  |  Entree : Valider  |  F11 : Plein ecran";
    DrawTextFitted(navBuf, static_cast<int>(L.leftPanelX + 6.0f),
                   static_cast<int>(sh - L.bottomBarH + (L.bottomBarH - 13.0f) * 0.5f),
                   static_cast<int>(sw - 44.0f), std::clamp(static_cast<int>(std::round(12.5f * sc)), 10, 15),
                   9, kUi.textSecondary);
}

// ============================================================================
// Pause Menu
// ============================================================================

namespace {

struct PauseLayout {
    UiMetrics m;
    float bx, by, bw, bh;
    float listY;
    float rowStep;
    float rowH;
    float footY;
};

PauseLayout ComputePauseLayout() {
    PauseLayout P{};
    P.m = ComputeUiMetrics();
    const float sc = P.m.scale;
    P.bw = std::clamp(std::round(520.0f * sc), 440.0f, P.m.sw - 40.0f);
    P.bh = std::clamp(std::round(700.0f * sc), 520.0f, P.m.sh - 34.0f);
    P.bx = (P.m.sw - P.bw) * 0.5f;
    P.by = (P.m.sh - P.bh) * 0.5f;
    P.listY = P.by + std::round(62.0f * sc);
    const float footH = std::round(32.0f * sc);
    P.footY = P.by + P.bh - footH;
    const float avail = std::max(280.0f, P.footY - P.listY - 8.0f);
    P.rowStep = avail / static_cast<float>(PauseRowCount);
    P.rowH    = std::max(18.0f, P.rowStep - 4.0f);
    return P;
}

Rectangle PauseRowRect(const PauseLayout& P, int row) {
    return Rectangle{ P.bx + 20.0f, P.listY + static_cast<float>(row) * P.rowStep, P.bw - 40.0f, P.rowH };
}

Rectangle PauseSliderRect(const PauseLayout& P, int row) {
    Rectangle rr = PauseRowRect(P, row);
    float w = std::clamp(rr.width * 0.34f, 116.0f, 190.0f);
    return Rectangle{ rr.x + rr.width - w - 10.0f, rr.y + 2.0f, w, rr.height - 4.0f };
}

Rectangle PauseArrowRect(const PauseLayout& P, int row, bool rightSide) {
    Rectangle rr = PauseRowRect(P, row);
    float h  = std::clamp(rr.height - 6.0f, 15.0f, 22.0f);
    float w  = std::round(24.0f * P.m.scale);
    float y  = rr.y + (rr.height - h) * 0.5f;
    float xr = rr.x + rr.width - w - 6.0f;
    float xl = xr - w - 5.0f;
    return Rectangle{ rightSide ? xr : xl, y, w, h };
}

} // namespace

MenuAction HudAndMenus::UpdatePauseMenu(const ControlInput& input, Settings& s, CameraMode& camMode,
                                        bool& outClickSfx, NetSession* net) {
    outClickSfx = false;
    if (voicePanel_) return UpdateVoicePanel(input, s, net, outClickSfx);
    const bool isMultiplayer = net != nullptr;
    if (pauseIdx_ < 0 || pauseIdx_ >= PauseRowCount) pauseIdx_ = 0;

    const PauseLayout P = ComputePauseLayout();
    const Vector2 mouse = GetMousePosition();
    const bool mouseMoved = (Vector2LengthSqr(GetMouseDelta()) > 0.25f);
    const bool mouseClick = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool mouseDown  = IsMouseButtonDown(MOUSE_BUTTON_LEFT);

    // Active mouse slider drag in Pause (SFX / Music volume)
    if (draggingSlider_ >= 0 && mouseDown) {
        if (draggingSlider_ == PauseSfxVol || draggingSlider_ == PauseMusicVol) {
            Rectangle sr = PauseSliderRect(P, draggingSlider_);
            float f = std::clamp((mouse.x - sr.x) / std::max(1.0f, sr.width), 0.0f, 1.0f);
            int v = std::clamp(static_cast<int>(std::round(f * 20.0f)) * 5, 0, 100);
            if (draggingSlider_ == PauseSfxVol && v != s.masterVolume) {
                s.masterVolume = v;
                s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                return MenuAction::SettingsChanged;
            }
            if (draggingSlider_ == PauseMusicVol && v != s.musicVolume) {
                s.musicVolume = v;
                s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                return MenuAction::SettingsChanged;
            }
            return MenuAction::None;
        }
    }

    if (input.menuBack) {
        draggingSlider_ = -1;
        return MenuAction::ResumeRace;
    }
    if (input.menuUp)   { pauseIdx_ = (pauseIdx_ - 1 + PauseRowCount) % PauseRowCount; outClickSfx = true; }
    if (input.menuDown) { pauseIdx_ = (pauseIdx_ + 1) % PauseRowCount; outClickSfx = true; }

    bool confirm = input.menuConfirm;
    int  delta   = (input.menuRight ? 1 : (input.menuLeft ? -1 : 0));

    for (int i = 0; i < PauseRowCount; ++i) {
        Rectangle rowRec = PauseRowRect(P, i);
        if (!CheckCollisionPointRec(mouse, rowRec)) continue;
        if (mouseMoved && pauseIdx_ != i) {
            pauseIdx_ = i;
            outClickSfx = true;
        }
        if (mouseClick) {
            pauseIdx_ = i;
            if (i == PauseSfxVol || i == PauseMusicVol) {
                Rectangle sr = PauseSliderRect(P, i);
                Rectangle hitSr{ sr.x - 8.0f, sr.y - 2.0f, sr.width + 16.0f, sr.height + 4.0f };
                if (CheckCollisionPointRec(mouse, hitSr)) {
                    draggingSlider_ = i;
                    float f = std::clamp((mouse.x - sr.x) / std::max(1.0f, sr.width), 0.0f, 1.0f);
                    int v = std::clamp(static_cast<int>(std::round(f * 20.0f)) * 5, 0, 100);
                    if (i == PauseSfxVol) s.masterVolume = v;
                    else                  s.musicVolume  = v;
                    s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                    outClickSfx = true;
                    return MenuAction::SettingsChanged;
                }
            }
            bool unused = false;
            const bool isArrow = i == PauseCamera || (PauseOption(i) >= 0 && !OptionIsOn(s, PauseOption(i), unused));
            if (isArrow && CheckCollisionPointRec(mouse, PauseArrowRect(P, i, false))) {
                delta = -1;
            } else if (isArrow && CheckCollisionPointRec(mouse, PauseArrowRect(P, i, true))) {
                delta = 1;
            } else {
                confirm = true;
            }
        }
        break;
    }

    if (PauseOption(pauseIdx_) >= 0) {
        if (!confirm && delta == 0) return MenuAction::None;
        outClickSfx = true;
        return ChangeOption(s, PauseOption(pauseIdx_), delta != 0 ? delta : 1);
    }

    if (confirm) {
        switch (pauseIdx_) {
            case PauseResume:        return MenuAction::ResumeRace;
            case PauseRestart:       return isMultiplayer ? MenuAction::None : MenuAction::RestartRace;
            case PauseCamera: {
                int nextCam = (static_cast<int>(camMode) + 1) % kCameraModeCount;
                camMode = static_cast<CameraMode>(nextCam);
                s.cameraMode = camMode;
                outClickSfx = true;
                return MenuAction::SettingsChanged;
            }
            case PauseSfxVol:
                s.muted = !s.muted;
                outClickSfx = true;
                return MenuAction::SettingsChanged;
            case PauseMusicVol:
                s.musicVolume = (s.musicVolume > 0) ? 0 : 40;
                s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                outClickSfx = true;
                return MenuAction::SettingsChanged;
            case PauseMusicNext:
                outClickSfx = true;
                return MenuAction::NextMusicTrack;
            case PauseVoice:
                outClickSfx = true;
                OpenVoicePanel();
                return MenuAction::None;
            case PauseReturnMenu:
                return MenuAction::ReturnToMenu;
            default: break;
        }
    }

    if (delta != 0) {
        switch (pauseIdx_) {
            case PauseCamera: {
                int nextCam = (static_cast<int>(camMode) + delta + kCameraModeCount) % kCameraModeCount;
                camMode = static_cast<CameraMode>(nextCam);
                s.cameraMode = camMode;
                outClickSfx = true;
                return MenuAction::SettingsChanged;
            }
            case PauseSfxVol:
                s.muted = false;
                s.masterVolume = std::clamp(s.masterVolume + delta * 10, 0, 100);
                s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                outClickSfx = true;
                return MenuAction::SettingsChanged;
            case PauseMusicVol:
                s.muted = false;
                s.musicVolume = std::clamp(s.musicVolume + delta * 5, 0, 100);
                s.muted = (s.masterVolume == 0 && s.musicVolume == 0);
                outClickSfx = true;
                return MenuAction::SettingsChanged;
            case PauseMusicNext:
                outClickSfx = true;
                return MenuAction::NextMusicTrack;
            default: break;
        }
    }
    return MenuAction::None;
}

void HudAndMenus::DrawPauseMenu(const Settings& s, CameraMode camMode, const NetSession* net) const {
    const bool isMultiplayer = net != nullptr;
    const PauseLayout P = ComputePauseLayout();
    const float sc = P.m.scale;
    const float fade = overlayFade_;
    const Vector2 mouse = GetMousePosition();

    DrawRectangle(0, 0, static_cast<int>(P.m.sw), static_cast<int>(P.m.sh), WithAlpha(kUi.bgBackdrop, fade));

    Color accent = isMultiplayer ? kUi.emerald : kUi.gold;
    DrawGlassCard({ P.bx, P.by, P.bw, P.bh }, 0.05f, kUi.bgDeep,
                  Color{ accent.r, accent.g, accent.b, 195 }, accent, true, fade, true);

    const char* title = isMultiplayer ? "PAUSE - COMBAT EN COURS" : "PAUSE";
    int tf = std::clamp(static_cast<int>(std::round((isMultiplayer ? 20.0f : 28.0f) * sc)), 16, 36);
    int tw = UiMeasureText(title, tf);
    DrawCrispText(title, static_cast<int>(P.bx + (P.bw - static_cast<float>(tw)) * 0.5f),
                  static_cast<int>(P.by + std::round(16.0f * sc)), tf, WithAlpha(accent, fade), WithAlpha(BLACK, fade), 2);
    DrawLineEx({ P.bx + 20.0f, P.listY - 8.0f }, { P.bx + P.bw - 20.0f, P.listY - 8.0f },
               1.0f, WithAlpha(kUi.borderSubtle, fade));

    const char* labels[PauseRowCount] = {
        "REPRENDRE LE COMBAT",
        isMultiplayer ? "Recommencer (indisp. multi)" : "Recommencer le combat",
        "Camera",
        "", "", "", "", "", "", "", "", "", "", "", // Graphics options
        "Volume Moteur / SFX",
        "Volume Musique",
        "Piste active",
        "Voix entre les joueurs",
        isMultiplayer ? "Quitter le combat multi" : "Retour au menu principal"
    };

    const int lblFont = std::clamp(static_cast<int>(P.rowH * 0.56f), 11, 17);
    const MusicTrackInfo& trk = GetMusicTrackInfo(s.musicTrackIndex);

    for (int i = 0; i < PauseRowCount; ++i) {
        Rectangle r = PauseRowRect(P, i);
        bool sel = (i == pauseIdx_);
        bool hov = CheckCollisionPointRec(mouse, r);
        bool disabled = (isMultiplayer && i == PauseRestart);
        float cy = r.y + r.height * 0.5f;

        Color rowAc = (i == PauseResume) ? kUi.success
                    : (i == PauseReturnMenu) ? kUi.danger
                    : (i == PauseMusicVol || i == PauseMusicNext) ? kUi.magenta : kUi.info;

        Color bg = disabled ? Color{ 16, 20, 32, 130 }
                 : sel ? Color{ rowAc.r, rowAc.g, rowAc.b, 56 }
                 : (hov ? kUi.bgRowHover : kUi.bgRow);
        DrawRectangleRounded(r, 0.22f, 5, WithAlpha(bg, fade));
        if (sel && !disabled) {
            DrawRectangleRoundedLinesEx(r, 0.22f, 5, 1.3f, WithAlpha(rowAc, fade));
            DrawRectangleRounded({ r.x, r.y + 2.0f, 3.5f, r.height - 4.0f }, 0.5f, 4, WithAlpha(rowAc, fade));
        }

        if (i == PauseResume || i == PauseRestart || i == PauseReturnMenu) {
            int f = FitFontSize(labels[i], static_cast<int>(r.width - 24.0f), lblFont, 10);
            int wTxt = UiMeasureText(labels[i], f);
            Color tc = disabled ? kUi.textMuted : (sel ? WHITE : (i == PauseResume ? kUi.success : (i == PauseReturnMenu ? Color{ 255, 136, 136, 255 } : kUi.textPrimary)));
            DrawCrispText(labels[i], static_cast<int>(r.x + (r.width - static_cast<float>(wTxt)) * 0.5f),
                          static_cast<int>(cy - static_cast<float>(f) * 0.5f),
                          f, WithAlpha(tc, fade), WithAlpha(BLACK, fade), 1);
            continue;
        }

        const int option = PauseOption(i);
        DrawTextFitted(option >= 0 ? OptionLabel(option) : labels[i], static_cast<int>(r.x + 12.0f), static_cast<int>(cy - static_cast<float>(lblFont) * 0.5f),
                       static_cast<int>(r.width * 0.44f), lblFont, 10,
                       sel ? WHITE : kUi.textSecondary, sel, 1, fade);

        bool val = false;
        if (option >= 0 && OptionIsOn(s, option, val)) {
            float th = std::clamp(r.height - 6.0f, 15.0f, 20.0f);
            float tw2 = std::round(th * 2.25f);
            DrawToggleSwitch({ r.x + r.width - tw2 - 10.0f, cy - th * 0.5f, tw2, th }, val, kUi.info, hov, fade);
        } else if (i == PauseSfxVol || i == PauseMusicVol) {
            Rectangle sr = PauseSliderRect(P, i);
            int val = (i == PauseSfxVol) ? s.masterVolume : s.musicVolume;
            float frac = s.muted ? 0.0f : (static_cast<float>(val) / 100.0f);
            char vBuf[16];
            if (s.muted || val == 0) std::snprintf(vBuf, sizeof(vBuf), "MUET");
            else                     std::snprintf(vBuf, sizeof(vBuf), "%d%%", val);
            DrawSliderControl(sr, frac, rowAc, sel || (draggingSlider_ == i), CheckCollisionPointRec(mouse, sr), vBuf, sc, fade);
        } else if (i == PauseVoice) {
            DrawTextRightFitted((std::string(VoiceModeLabel(s.voiceMode)) + "  >").c_str(), static_cast<int>(r.x + r.width - 12.0f), static_cast<int>(cy - static_cast<float>(lblFont) * 0.5f),
                                static_cast<int>(r.width * 0.5f), lblFont, 10, sel ? WHITE : kUi.emerald, sel, 1, fade);
        } else if (i == PauseMusicNext) {
            float pillW = std::round(86.0f * sc);
            float pillH = std::max(16.0f, r.height - 6.0f);
            Rectangle pill{ r.x + r.width - pillW - 8.0f, cy - pillH * 0.5f, pillW, pillH };
            DrawPillBadge(pill, "SUIVANTE", std::clamp(static_cast<int>(std::round(11.0f * sc)), 9, 13),
                          (sel || hov) ? kUi.magenta : Color{ 158, 42, 132, 190 }, kUi.magenta, WHITE, fade);
            char trkBuf[64];
            std::snprintf(trkBuf, sizeof(trkBuf), "%02d/43 %s", trk.id + 1, trk.title);
            int maxW = static_cast<int>(pill.x - (r.x + r.width * 0.34f) - 10.0f);
            DrawTextRightFitted(trkBuf, static_cast<int>(pill.x - 8.0f),
                                static_cast<int>(cy - static_cast<float>(lblFont - 1) * 0.5f),
                                std::max(40, maxW), std::max(10, lblFont - 1), 9, kUi.gold, false, 0, fade);
        } else {
            Rectangle al = PauseArrowRect(P, i, false);
            Rectangle ar = PauseArrowRect(P, i, true);
            DrawArrowPair(al, ar, sel, mouse, kUi.info, fade);
            const std::string vStr = (i == PauseCamera) ? CameraModeLabel(camMode) : OptionValue(s, option);
            int maxW = static_cast<int>(al.x - (r.x + r.width * 0.44f) - 8.0f);
            DrawTextRightFitted(vStr.c_str(), static_cast<int>(al.x - 8.0f),
                                static_cast<int>(cy - static_cast<float>(lblFont) * 0.5f),
                                std::max(40, maxW), lblFont, 10, sel ? WHITE : kUi.info, sel, 1, fade);
        }
    }

    DrawLineEx({ P.bx + 20.0f, P.footY }, { P.bx + P.bw - 20.0f, P.footY }, 1.0f, WithAlpha(kUi.borderSubtle, fade));
    const bool pad = IsGamepadAvailable(0);
    const std::string keyTip = ActionLabel(s, GameAction::FirePrimary, pad) + " : gatling | " + ActionLabel(s, GameAction::FireSecondary, pad) + " : arme | "
        + ActionLabel(s, GameAction::Nitro, pad) + " : nitro + capacite | "
        + ActionLabel(s, GameAction::Handbrake, pad) + " : frein a main | " + ActionLabel(s, GameAction::Camera, pad) + " : camera";
    DrawTextFitted(keyTip.c_str(), static_cast<int>(P.bx + 20.0f), static_cast<int>(P.footY + std::round(9.0f * sc)),
                   static_cast<int>(P.bw - 40.0f), std::clamp(static_cast<int>(std::round(11.5f * sc)), 9, 14),
                   9, kUi.textMuted, false, 0, fade);
    if (voicePanel_) DrawVoicePanel(s, net);
}

float HudAndMenus::DrawFpsCounter(const Settings& settings, float yOverride) const {
    if (!settings.showFps) return (yOverride >= 0.0f) ? yOverride : 0.0f;
    const UiMetrics m = ComputeUiMetrics();
    const float sc = m.scale;
    fpsMeter_.Add(GetFrameTime());
    const int fps = std::max(1, static_cast<int>(std::round(fpsMeter_.shownFps)));

    Color col = (fps >= 60) ? kUi.success : ((fps >= 35) ? kUi.warning : kUi.danger);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%3d FPS  |  %.1f ms", fps, fpsMeter_.shownMs);
    int f = std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 15);
    float w = std::max(std::round(148.0f * sc), static_cast<float>(UiMeasureText(buf, f)) + 20.0f);
    float h = std::round(24.0f * sc);
    float y = (yOverride >= 0.0f) ? yOverride : m.pad;
    float x = m.sw - w - m.pad;
    DrawPillBadge({ x, y, w, h }, buf, f, Color{ 10, 16, 28, 212 }, col, col);
    return y + h + std::round(6.0f * sc);
}

} // namespace game

#include "hud_deathmatch.inl"
#include "hud_multiplayer.inl"
#include "hud_voice.inl"
