#include "car_look.h"
#include "profile.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

struct LookRng {
    uint32_t s;
    uint32_t Next() {
        s += 0x9E3779B9u;
        uint32_t z = s;
        z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13)) * 0xC2B2AE35u;
        return z ^ (z >> 16);
    }
    float F(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(Next() & 0xFFFFFFu) / 16777216.0f; }
    int   I(int n)              { return static_cast<int>(Next() % static_cast<uint32_t>(n)); }
    bool  Chance(float p)       { return F(0.0f, 1.0f) < p; }
};

struct NamedColor { Color c; const char* name; };

// Neutral bases a real workshop would use: always look good with any vivid accent
const NamedColor kNeutrals[] = {
    { {  34,  36,  42, 255 }, "NOIR" },     { { 232, 234, 236, 255 }, "BLANC" },
    { { 104, 110, 118, 255 }, "ACIER" },    { { 176, 156, 116, 255 }, "SABLE" },
    { {  88,  98,  62, 255 }, "OLIVE" },    { { 168, 176, 186, 255 }, "ARGENT" }
};

const char* HueName(float h) {
    if (h < 12.0f || h >= 345.0f) return "ROUGE";
    if (h < 38.0f)  return "ORANGE";
    if (h < 66.0f)  return "JAUNE";
    if (h < 95.0f)  return "CITRON";
    if (h < 155.0f) return "VERT";
    if (h < 195.0f) return "TURQUOISE";
    if (h < 250.0f) return "BLEU";
    if (h < 290.0f) return "VIOLET";
    return "MAGENTA";
}

float Luma(Color c) { return (0.30f * c.r + 0.59f * c.g + 0.11f * c.b) / 255.0f; }

struct Paint { NamedColor a, b, t; };

// The colours only depend on the style number: changing vehicle keeps the player's paint
Paint MakePaint(int look) {
    LookRng r{ static_cast<uint32_t>(look) * 2654435761u + 0xC0104u };
    auto vivid = [&](float h) {
        h = std::fmod(h + 720.0f, 360.0f);
        return NamedColor{ ColorFromHSV(h, r.F(0.72f, 0.95f), r.F(0.70f, 0.96f)), HueName(h) };
    };
    const float hue = r.F(0.0f, 360.0f);
    static const float kHarmony[5] = { 180.0f, 150.0f, 210.0f, 120.0f, 32.0f };
    const float other = hue + kHarmony[r.I(5)];
    Paint p{};
    const int scheme = r.I(10);
    if (scheme < 4)      { p.a = vivid(hue);           p.b = kNeutrals[r.I(2)]; }  // Vivid body, black or white
    else if (scheme < 7) { p.a = kNeutrals[r.I(6)];    p.b = vivid(hue); }         // Neutral body, vivid pattern
    else                 { p.a = vivid(hue);           p.b = vivid(other); }       // Two clashing colours
    // A pattern nobody can see is a waste: force a brightness gap
    if (std::fabs(Luma(p.a.c) - Luma(p.b.c)) < 0.22f) p.b = (Luma(p.a.c) > 0.45f) ? kNeutrals[0] : kNeutrals[1];
    p.t = vivid(other);
    return p;
}

} // namespace

const char* CountryName(int country) {
    static const char* kNames[kCountryCount] = { "FRANCE", "BELGIQUE", "SUISSE", "ALLEMAGNE", "ITALIE", "ESPAGNE", "ROYAUME-UNI", "SUEDE", "ETATS-UNIS", "CANADA", "BRESIL", "JAPON" };
    return kNames[std::clamp(country, 0, kCountryCount - 1)];
}

CarLook MakeCarLook(DmArchetype arch, LookCode fullLook) {
    const int look = static_cast<int>(fullLook & 0xFFFF); // The spikes are an equipment, not a part of the style
    const Paint p = MakePaint(look);
    LookRng r{ static_cast<uint32_t>(look) * 1597334677u + 0x51ED270Bu };
    CarLook k{};
    k.primary = p.a.c; k.secondary = p.b.c; k.tertiary = p.t.c;
    k.pattern = static_cast<PaintPattern>(r.I(static_cast<int>(PaintPattern::Count)));
    static const float kGloss[3] = { 0.18f, 0.62f, 1.0f };
    k.gloss = kGloss[r.I(3)];
    k.wear  = r.F(0.05f, 0.75f);
    k.finish = std::min(LookPaint(fullLook), kPaintCount - 1);
    k.country = std::min(LookCountry(fullLook), kCountryCount - 1);
    k.seed  = r.F(0.0f, 60.0f);
    static const Color kRims[5] = {
        { 206, 214, 224, 255 }, { 226, 182, 58, 255 }, { 122, 128, 138, 255 }, { 238, 240, 244, 255 }, { 0, 0, 0, 0 }
    };
    k.rim = kRims[r.I(5)];
    if (k.rim.a == 0) k.rim = p.t.c;
    k.caliper = p.t.c;
    k.glow    = ColorFromHSV(ColorToHSV(p.t.c).x, 0.92f, 1.0f);

    if (k.finish) { k.gloss = k.finish == 1 || k.finish == 6 ? 0.45f : 1.0f; k.wear *= 0.35f; } // Nobody lets gold rust
    if (k.finish >= kPaintFlag) { // These draw the whole body themselves: the trim goes with them
        static const Color kFlagTrim[kCountryCount] = { { 30, 30, 34, 255 }, { 30, 30, 34, 255 }, { 206, 24, 34, 255 }, { 30, 30, 34, 255 }, { 30, 30, 34, 255 }, { 178, 22, 34, 255 },
                                                        { 14, 40, 112, 255 }, { 0, 84, 150, 255 }, { 22, 38, 92, 255 }, { 204, 24, 34, 255 }, { 0, 128, 60, 255 }, { 236, 236, 236, 255 } };
        static const Color kTrim[5] = { { 70, 74, 86, 255 }, { 236, 168, 172, 255 }, { 26, 92, 36, 255 }, { 226, 138, 26, 255 }, { 24, 24, 26, 255 } };
        k.secondary = k.finish == kPaintFlag ? kFlagTrim[k.country] : kTrim[k.finish - kPaintFlag - 1];
        k.wear *= 0.5f;
        if (k.finish != 9 && k.finish != 8) k.gloss = 0.62f;
    }

    // Equipment: every archetype has its own habits, nothing is ever fully excluded by accident
    LookRng e{ static_cast<uint32_t>(look) * 3266489917u + static_cast<uint32_t>(arch) * 668265263u + 77u };
    k.front     = e.I(4);
    k.hood      = e.I(4);
    k.side      = e.I(4);
    k.roof      = e.I(4);
    k.rimStyle  = e.I(5);
    k.headlight = e.I(3);
    k.taillight = e.I(3);
    k.guard     = e.I(3);
    k.exhaust   = e.I(3);
    k.rear      = e.I(4);
    k.flares    = e.Chance(0.65f);
    k.hubSpikes = e.Chance(0.35f);
    k.scaleW    = e.F(0.97f, 1.04f);
    k.scaleH    = e.F(0.96f, 1.05f);
    k.cabShift  = e.F(-0.10f, 0.10f);
    if (arch == DmArchetype::Interceptor) {
        if (k.rear == 3)    k.rear = 1;         // No luggage on a racer
        if (k.exhaust == 2) k.exhaust = 1;
        if (k.guard == 2 && e.Chance(0.5f)) k.guard = 0;
    } else if (arch == DmArchetype::Juggernaut) {
        if (k.rear == 1)     k.rear = 3;
        if (k.rimStyle == 0) k.rimStyle = 3;
        if (k.guard == 0)    k.guard = 2;
        k.flares = true;
    }
    // Silhouette: some equipment only makes sense on some bodies
    k.body = static_cast<int>((fullLook & kLookBodyMask) >> kLookBodyShift);
    if (arch == DmArchetype::Interceptor) {
        if (k.body == 2) { k.hood = 0; if (k.rear) k.rear = 0; }  // Twin fins instead of a wing. Cabin too far forward for a scoop
    } else if (arch == DmArchetype::ArmoredMuscle) {
        if (k.body == 1 && k.rear != 1) k.rear = 3;               // The bed carries the rack
        if (k.body == 2 && k.rear == 3) k.rear = 1;               // The rack would block the cannon
        if (k.body == 3) { k.hood = 2; if (k.rear != 3) k.rear = 0; } // A hot rod shows its engine, not a wing
    } else {
        if ((k.body == 1 || k.body == 3) && k.hood == 2) k.hood = 0; // Short bonnet
        if (k.body == 2) k.exhaust = 2;                           // Stacks behind the cabin
    }
    if (fullLook & kLookSpikes) k.front = 0;
    else if (k.front == 0)      k.front = 2;
    return k;
}

const char* CarBodyName(DmArchetype arch, int body) {
    static const char* kBodies[kDmArchetypeCount][kLookBodyCount] = {
        { "COUPE",    "BREAK DE CHASSE", "PROTOTYPE", "LONG CAPOT" },
        { "FASTBACK", "PICK-UP",         "BREAK",     "HOT-ROD" },
        { "CAMION",   "FOURGON",         "TRACTEUR",  "COIN BLINDE" }
    };
    return kBodies[std::clamp(static_cast<int>(arch), 0, kDmArchetypeCount - 1)][std::clamp(body, 0, kLookBodyCount - 1)];
}

std::string CarLookName(DmArchetype arch, LookCode look) {
    static const char* kPatterns[static_cast<int>(PaintPattern::Count)] = {
        "UNI", "DOUBLE BANDE", "ECLAIR", "BICOLORE", "CAMOUFLAGE", "FLAMMES", "CHEVRONS", "NUMERIQUE", "DAMIER"
    };
    const Paint p = MakePaint(static_cast<int>(look & 0xFFFF));
    const CarLook k = MakeCarLook(arch, look);
    if (k.finish == kPaintFlag) return std::string("DRAPEAU - ") + CountryName(k.country);
    if (k.finish > kPaintFlag)  return std::string("PEINTURE ") + GetPerkName(PerkKind::Paint, k.finish);
    if (k.finish) return std::string("PEINTURE ") + GetPerkName(PerkKind::Paint, k.finish) + " - " + kPatterns[static_cast<int>(k.pattern)];
    return std::string(p.a.name) + " / " + p.b.name + " - " + kPatterns[static_cast<int>(k.pattern)];
}

std::string CarLookGear(DmArchetype arch, LookCode look) {
    static const char* kFront[4] = { "Barre a pointes", "Chasse-corps", "Pare-buffle", "Lames" };
    static const char* kRear[4]  = { "becquet", "aileron GT", "double aileron", "porte-roue" };
    static const char* kHood[4]  = { "capot ventile", "prise d'air", "compresseur", "capot bombe" };
    static const char* kSide[4]  = { "bas de caisse", "blindage rivete", "echappements lateraux", "flancs a pointes" };
    const CarLook k = MakeCarLook(arch, look);
    return std::string(kFront[k.front]) + ", " + kHood[k.hood] + ", " + kSide[k.side] + ", " + kRear[k.rear];
}

} // namespace game
