// ============================================================================
//  CelestialIcon.h  -  Vector (code-drawn) icons for celestial targets: the
//  Sun, Moon, planets (rocky / gas-giant / ringed / ice-giant), stars, and
//  deep-sky objects (galaxy / nebula / cluster). Zero storage - rendered with
//  M5GFX primitives, classified from the object's name. Mirrors SatIcon.
// ============================================================================
#pragma once
#include <M5Unified.h>

namespace CelestialIcon {
    enum Type { SUN, MOON, ROCKY, GASGIANT, RINGED, ICEGIANT, STAR, GALAXY, NEBULA, CLUSTER, PLANE, BALLOON, COMET };

    // Pick an icon type from a celestial object's name (case-insensitive).
    Type classify(const char* name);

    // Short human label for the type (e.g. "ringed planet", "nebula").
    const char* typeName(Type t);

    // Draw the icon centered at (cx,cy), fitting an s-by-s pixel box.
    void draw(LovyanGFX& gfx, Type t, int cx, int cy, int s);

    // Draw the Moon at a specific phase (accurate terminator). illum is the
    // illuminated fraction 0..1; waxing picks which limb is lit. Use this instead
    // of draw(MOON) when the live phase is known.
    void drawMoonPhase(LovyanGFX& gfx, int cx, int cy, int s, float illum, bool waxing);
}
