// ============================================================================
//  Aircraft.h  -  Live ADS-B aircraft as a pointing target.
//
//  No SDR on board, so positions come from a free online feed (airplanes.live)
//  over WiFi. We fetch the planes near the observer, rank them by elevation,
//  and dead-reckon each one's position between fetches (from its ground speed +
//  track) so the head tracks smoothly. Output is topocentric az/el via an
//  ECEF->ENU look-angle - the same convention the head + Sky/Ephem use.
//
//  Online-only: needs WiFi + the feed; nothing is cached.
// ============================================================================
#pragma once
#include <Arduino.h>
#include "Sky.h"   // Target

namespace Aircraft {
    void setSite(double latDeg, double lonDeg, double altM);
    void setRadius(int nm);                 // search radius (nautical miles)

    // Fetch the nearby aircraft (blocking HTTP, ~hundreds of ms). Returns the
    // count kept (highest-elevation first), or -1 on failure. Call throttled.
    // Preserves the plane we're following across fetches (sticky), so the head
    // and HUD don't jump when the ranking shuffles.
    int  refresh();
    int  count();
    int  currentIndex();                    // index of the plane we're following
    int  lastCode();                        // last fetch result (HTTP status / <0 sentinel)
    const char* nameAt(int i);              // callsign of plane i (for the web list)

    // Look-angle Target for the currently-followed plane, dead-reckoned to nowMs
    // (millis()) in both position AND altitude. valid = head can point at it now.
    Target current(uint32_t nowMs);
    void   selectStep(int dir);             // browse to the next(+1)/prev(-1) plane (manual)
    void   autoSelect();                    // resume automatic best-reachable selection
}
