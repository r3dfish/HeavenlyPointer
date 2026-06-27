// ============================================================================
//  Starlink.h  -  Track a freshly-launched Starlink "train".
//
//  After each SpaceX launch ~20-60 Starlinks deploy in a tight string ("the
//  train") and fly in a line for days before raising to their operational
//  orbit and spreading out - a spectacular naked-eye string of moving dots.
//
//  We can't load the whole Starlink constellation (thousands of sats), so we
//  fetch Celestrak's "last 30 days' launches" group, keep only the freshly-
//  launched Starlinks (still at low, pre-raise altitude), cluster them by
//  orbital plane (RAAN) and pick the freshest substantial cluster - that's the
//  current train. We then SGP4-track it like satellites: point the head at the
//  most-overhead member (so it sweeps along the line) and count down to the
//  next train pass. Online to (re)fetch; cached + propagated offline after.
// ============================================================================
#pragma once
#include <Arduino.h>
#include "Sky.h"   // Target, Sky::NextPass

namespace Starlink {
    void setSite(double latDeg, double lonDeg, double altM);
    void setMinElevation(float deg);

    // Download last-30-days, identify the freshest train, cache + load it.
    // Blocking (~5-10s for the ~95KB catalog). Returns the train size, or -1.
    int  fetch();
    // Load a previously cached train from flash (no network). Returns size.
    int  load();

    int      trainSize();            // members in the identified train (0 = none)
    double   trainAltKm();           // representative (median-ish) train altitude
    float    trainInc();             // orbital inclination (deg) - ~53 std, ~97 polar
    uint32_t fetchedAt();            // unix UTC of the last SUCCESSFUL fetch (0 = never)
    uint32_t lastAttempt();          // unix UTC of the last fetch attempt (success or fail)
    const char* leadName();          // name of the current most-overhead member

    // Track the train for time `nowUtc`: the highest member the head can point at
    // (valid=false if none of the train is reachable/up right now).
    Target update(time_t nowUtc);
    // Next time the train rises into reach (for the parked countdown).
    Sky::NextPass nextPass(time_t nowUtc);
}
