#pragma once

#include "config.h"
#include "raylib.h"
#include <cstdint>
#include <string>

namespace game {

// Paint patterns drawn by the lighting shader (uCarPaint.x)
enum class PaintPattern : int {
    Plain = 0, TwinStripes, SideSlash, TwoTone, Camo, Flames, Chevrons, Digital, Checkers, Count
};

// Everything that makes one car different from another. Pure function of (style number, archetype):
// the same number gives the same car on every machine, and nothing else has to be sent or saved.
struct CarLook {
    Color primary{}, secondary{}, tertiary{};
    Color rim{}, caliper{}, glow{};
    PaintPattern pattern = PaintPattern::Plain;
    float gloss      = 0.7f;   // 0.15 = matte military paint, 1 = deep clear coat
    float wear       = 0.2f;   // Dirt, rust and stone chips
    float seed       = 0.0f;   // Offsets the noise of the pattern

    int   front      = 0;      // 0 spiked bar, 1 plough, 2 bull bar + winch, 3 vertical blades
    int   rear       = 0;      // 0 ducktail, 1 GT wing, 2 twin deck, 3 cargo rack + spare wheel
    int   hood       = 0;      // 0 vents, 1 scoop, 2 blower, 3 power dome
    int   side       = 0;      // 0 skirts, 1 bolted plates, 2 side pipes, 3 spiked sills
    int   roof       = 0;      // 0 bare, 1 light bar, 2 antennas, 3 air intake
    int   guard      = 0;      // 0 none, 1 vertical bars, 2 slats
    int   exhaust    = 0;      // 0 twin tips, 1 quad tips, 2 stacks
    int   rimStyle   = 0;      // 0 fine spokes, 1 twin Y, 2 rally, 3 armoured disc, 4 blades
    int   headlight  = 0;      // 0 round twins, 1 LED slits, 2 square blocks
    int   taillight  = 0;      // 0 full bar, 1 round twins, 2 vertical
    bool  flares     = true;   // Bolted wheel arch flares
    bool  hubSpikes  = false;
    float scaleW     = 1.0f;   // Small proportions jitter
    float scaleH     = 1.0f;
    float cabShift   = 0.0f;   // Cabin moved forwards or backwards (m)
};

// look: style number, plus kLookSpikes when the spiked bumper is mounted
CarLook     MakeCarLook(DmArchetype arch, int look);
std::string CarLookName(DmArchetype arch, int look); // "ROUGE / NOIR - CAMOUFLAGE"
std::string CarLookGear(DmArchetype arch, int look); // "Lame, aileron GT, compresseur"

} // namespace game
