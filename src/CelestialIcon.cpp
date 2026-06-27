// ============================================================================
//  CelestialIcon.cpp  -  see CelestialIcon.h
// ============================================================================
#include "CelestialIcon.h"
#include <string.h>
#include <ctype.h>
#include <math.h>

namespace CelestialIcon {
namespace {

// RGB565 palette.
constexpr uint16_t C_SUN   = 0xFEE0;  // bright yellow disk
constexpr uint16_t C_SUNR  = 0xFC60;  // orange rays / rim
constexpr uint16_t C_MOON  = 0xE73C;  // pale grey-white
constexpr uint16_t C_MOOND = 0x9CF3;  // crater grey
constexpr uint16_t C_ROCK  = 0xDD8C;  // rocky tan
constexpr uint16_t C_ROCKD = 0xAB47;  // darker tan
constexpr uint16_t C_JUP   = 0xE5CC;  // jupiter cream
constexpr uint16_t C_JUPB  = 0xBC68;  // band brown
constexpr uint16_t C_SPOT  = 0xC2A8;  // great red spot
constexpr uint16_t C_SAT   = 0xEEC9;  // saturn pale gold
constexpr uint16_t C_RING  = 0xC5F0;  // ring
constexpr uint16_t C_ICE   = 0x6EFF;  // ice-giant cyan-blue
constexpr uint16_t C_ICED  = 0x3D5F;  // ice-giant outline
constexpr uint16_t C_STAR  = 0xFFE8;  // star yellow-white
constexpr uint16_t C_GAL   = 0xB59F;  // galaxy lilac
constexpr uint16_t C_NEB   = 0xF38C;  // nebula pink
constexpr uint16_t C_NEB2  = 0x8BBF;  // nebula blue
constexpr uint16_t C_WHITE = 0xFFFF;

// Case-insensitive substring test (needle given in UPPER case).
bool has(const char* hay, const char* needle) {
    size_t nl = strlen(needle);
    for (; *hay; ++hay) {
        size_t i = 0;
        while (i < nl && hay[i] && toupper((unsigned char)hay[i]) == (unsigned char)needle[i]) i++;
        if (i == nl) return true;
    }
    return false;
}

}  // anonymous namespace

Type classify(const char* n) {
    if (has(n, "SUN"))     return SUN;
    if (has(n, "MOON"))    return MOON;
    if (has(n, "SATURN"))  return RINGED;
    if (has(n, "JUPITER")) return GASGIANT;
    if (has(n, "URANUS") || has(n, "NEPTUNE")) return ICEGIANT;
    if (has(n, "MERCURY") || has(n, "VENUS") || has(n, "MARS")) return ROCKY;
    // deep-sky, by distinctive name keyword
    if (has(n, "NEB") || has(n, "LAGOON") || has(n, "ORION") || has(n, "DUMBBELL") || has(n, "RING"))
        return NEBULA;
    if (has(n, "ANDROMEDA") || has(n, "WHIRLPOOL") || has(n, "BODE") || has(n, "SOMBRERO") || has(n, "GALAX"))
        return GALAXY;
    if (has(n, "PLEIADES") || has(n, "BEEHIVE") || has(n, "HERCULES") || has(n, "PTOLEMY"))
        return CLUSTER;
    return STAR;
}

const char* typeName(Type t) {
    switch (t) {
        case SUN:      return "the Sun";
        case MOON:     return "the Moon";
        case ROCKY:    return "planet";
        case GASGIANT: return "gas giant";
        case RINGED:   return "ringed planet";
        case ICEGIANT: return "ice giant";
        case GALAXY:   return "galaxy";
        case NEBULA:   return "nebula";
        case CLUSTER:  return "star cluster";
        case PLANE:    return "aircraft";
        case BALLOON:  return "balloon";
        case COMET:    return "comet";
        default:       return "star";
    }
}

void draw(LovyanGFX& g, Type t, int cx, int cy, int s) {
    auto k = [&](float f) { return (int)lroundf(s * f); };
    switch (t) {
        case SUN: {
            int r = k(0.27f);
            for (int a = 0; a < 360; a += 30) {
                float rd = a * 0.0174533f, c = cosf(rd), si = sinf(rd);
                g.drawLine(cx + (int)(c * r * 1.30f), cy + (int)(si * r * 1.30f),
                           cx + (int)(c * r * 1.75f), cy + (int)(si * r * 1.75f), C_SUNR);
            }
            g.fillCircle(cx, cy, r, C_SUN);
            g.drawCircle(cx, cy, r, C_SUNR);
            break;
        }
        case MOON: {
            int r = k(0.33f);
            g.fillCircle(cx, cy, r, C_MOON);
            g.fillCircle(cx + k(0.14f), cy - k(0.04f), r, TFT_BLACK);   // carve a crescent
            g.fillCircle(cx - k(0.12f), cy - k(0.05f), k(0.05f), C_MOOND);
            g.fillCircle(cx - k(0.05f), cy + k(0.13f), k(0.035f), C_MOOND);
            break;
        }
        case ROCKY: {
            int r = k(0.30f);
            g.fillCircle(cx, cy, r, C_ROCK);
            g.drawCircle(cx, cy, r, C_ROCKD);
            g.fillCircle(cx - k(0.10f), cy - k(0.08f), k(0.05f), C_ROCKD);
            g.fillCircle(cx + k(0.09f), cy + k(0.10f), k(0.04f), C_ROCKD);
            break;
        }
        case GASGIANT: {
            int r = k(0.31f);
            g.fillCircle(cx, cy, r, C_JUP);
            for (int dy = -r; dy <= r; ++dy) {                          // horizontal cloud bands
                if (((dy + r) / k(0.13f)) % 2) continue;
                int hw = (int)sqrt((double)r * r - (double)dy * dy);
                g.drawFastHLine(cx - hw, cy + dy, 2 * hw, C_JUPB);
            }
            g.fillCircle(cx + k(0.11f), cy + k(0.07f), k(0.06f), C_SPOT);  // red spot
            g.drawCircle(cx, cy, r, C_JUPB);
            break;
        }
        case RINGED: {
            // Ring drawn first; the body covers its center, leaving the side arcs.
            g.drawEllipse(cx, cy, k(0.46f), k(0.16f), C_RING);
            g.drawEllipse(cx, cy, k(0.40f), k(0.13f), C_RING);
            g.fillCircle(cx, cy, k(0.24f), C_SAT);
            g.drawCircle(cx, cy, k(0.24f), C_RING);
            break;
        }
        case ICEGIANT: {
            int r = k(0.30f);
            g.fillCircle(cx, cy, r, C_ICE);
            g.drawCircle(cx, cy, r, C_ICED);
            g.drawFastHLine(cx - k(0.22f), cy, k(0.44f), C_ICED);
            break;
        }
        case GALAXY: {
            g.fillEllipse(cx, cy, k(0.42f), k(0.19f), C_GAL);
            g.fillEllipse(cx, cy, k(0.15f), k(0.09f), C_WHITE);          // bright core
            g.fillCircle(cx - k(0.34f), cy - k(0.03f), k(0.03f), C_WHITE);
            g.fillCircle(cx + k(0.34f), cy + k(0.03f), k(0.03f), C_WHITE);
            break;
        }
        case NEBULA: {
            g.fillCircle(cx - k(0.10f), cy + k(0.02f), k(0.25f), C_NEB);
            g.fillCircle(cx + k(0.12f), cy - k(0.05f), k(0.22f), C_NEB2);
            g.fillCircle(cx + k(0.02f), cy + k(0.12f), k(0.17f), C_NEB);
            g.fillCircle(cx - k(0.05f), cy - k(0.05f), k(0.025f), C_WHITE);
            g.fillCircle(cx + k(0.11f), cy + k(0.06f), k(0.02f), C_WHITE);
            break;
        }
        case CLUSTER: {
            int r = k(0.04f);
            g.fillCircle(cx,             cy,             r,        C_WHITE);
            g.fillCircle(cx - k(0.20f),  cy - k(0.12f),  r,        C_WHITE);
            g.fillCircle(cx + k(0.18f),  cy - k(0.16f),  r,        C_WHITE);
            g.fillCircle(cx + k(0.22f),  cy + k(0.10f),  r,        C_WHITE);
            g.fillCircle(cx - k(0.16f),  cy + k(0.18f),  r,        C_WHITE);
            g.fillCircle(cx + k(0.02f),  cy - k(0.24f),  k(0.03f), C_WHITE);
            g.fillCircle(cx - k(0.26f),  cy + k(0.02f),  k(0.03f), C_WHITE);
            break;
        }
        case PLANE: {  // top-down airplane silhouette
            uint16_t c = 0xD69A;
            g.fillTriangle(cx - k(0.42f), cy + k(0.10f), cx + k(0.42f), cy + k(0.10f), cx, cy - k(0.20f), c); // wings
            g.fillRect(cx - k(0.05f), cy - k(0.40f), k(0.10f), k(0.78f), c);                                  // fuselage
            g.fillTriangle(cx - k(0.16f), cy + k(0.36f), cx + k(0.16f), cy + k(0.36f), cx, cy + k(0.22f), c); // tailplane
            break;
        }
        case BALLOON: {  // balloon envelope + payload string
            uint16_t env = 0xFD2C, pay = 0xCE59;
            g.fillCircle(cx, cy - k(0.12f), k(0.30f), env);                  // envelope
            g.fillTriangle(cx - k(0.10f), cy + k(0.14f), cx + k(0.10f), cy + k(0.14f), cx, cy + k(0.20f), env); // neck
            g.drawLine(cx, cy + k(0.20f), cx, cy + k(0.34f), 0x8410);        // string
            g.fillRect(cx - k(0.06f), cy + k(0.34f), k(0.12f), k(0.10f), pay); // payload box
            g.drawCircle(cx, cy - k(0.12f), k(0.30f), 0x8410);
            break;
        }
        case COMET: {  // bright nucleus (lower-right) with a tail streaming up-left
            uint16_t head = 0xCF3F, tail = 0x6D7E;
            int hx = cx + k(0.22f), hy = cy + k(0.22f);                      // nucleus position
            for (int t = 0; t < 3; ++t) {                                    // a few tail strands
                float sp = 0.10f * (t - 1);
                g.drawLine(hx, hy, cx - k(0.40f) + k(sp), cy - k(0.40f) - k(sp), tail);
            }
            g.fillCircle(hx, hy, k(0.13f), head);                            // coma
            g.fillCircle(hx, hy, k(0.05f), C_WHITE);                         // nucleus
            break;
        }
        default: {  // STAR - a filled 5-point star
            int ro = k(0.40f), ri = k(0.16f);
            int px[10], py[10];
            for (int i = 0; i < 10; ++i) {
                float a = (-90 + i * 36) * 0.0174533f;
                int rr = (i & 1) ? ri : ro;
                px[i] = cx + (int)(cosf(a) * rr);
                py[i] = cy + (int)(sinf(a) * rr);
            }
            for (int i = 0; i < 10; ++i)
                g.fillTriangle(cx, cy, px[i], py[i], px[(i + 1) % 10], py[(i + 1) % 10], C_STAR);
            break;
        }
    }
}

void drawMoonPhase(LovyanGFX& g, int cx, int cy, int s, float illum, bool waxing) {
    auto k = [&](float f) { return (int)lroundf(s * f); };
    int r = k(0.36f);
    if (illum < 0) illum = 0;
    if (illum > 1) illum = 1;
    g.fillCircle(cx, cy, r, 0x3186);                       // dark (earthshine) disk
    // Terminator is an ellipse: at each row its x = f*w, with f = 1-2*illum
    // running +1 (new) .. -1 (full). The lit side flips with waxing/waning.
    float f = 1.0f - 2.0f * illum;
    for (int dy = -r; dy <= r; ++dy) {
        int w = (int)lroundf(sqrtf((float)(r * r - dy * dy)));
        int x0, x1;
        if (waxing) { x0 = (int)lroundf(f * w); x1 =  w; }                  // lit on the right
        else        { x0 = -w;                  x1 = (int)lroundf(-f * w); } // lit on the left
        if (x1 > x0) g.drawFastHLine(cx + x0, cy + dy, x1 - x0 + 1, C_MOON);
    }
    g.drawCircle(cx, cy, r, C_MOOND);
}

}  // namespace CelestialIcon
