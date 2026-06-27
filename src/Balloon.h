// ============================================================================
//  Balloon.h  -  Track high-altitude balloons heard on APRS-IS.
//
//  High-altitude balloons (weather radiosondes + amateur "pico" balloons)
//  beacon their position over APRS. We keep a persistent, range-filtered
//  connection to the APRS-IS network and accumulate the balloons heard near
//  the observer (symbol 'O', aloft), then point the head at the most-overhead
//  one - the same sticky / prefer-reachable behaviour as the aircraft tracker.
//
//  Unlike a plane feed there's no request/response: balloons beacon every few
//  minutes, so we LISTEN continuously and let the list fill in over time.
//  Online-only; nothing is cached (positions go stale fast).
// ============================================================================
#pragma once
#include <Arduino.h>
#include "Sky.h"   // Target

namespace Balloon {
    void setSite(double latDeg, double lonDeg, double altM);
    void setRange(int km);                  // APRS-IS range filter radius

    void begin();                           // mark active (idempotent); service() connects
    void service(bool mayConnect);          // pump the socket; mayConnect gates (re)connect
    bool listening();                       // connected to APRS-IS right now
    bool started();                         // begin() has been called this session

    int  count();                           // balloons currently heard (aloft, not stale)
    int  currentIndex();
    const char* nameAt(int i);              // callsign of balloon i

    // Look-angle Target for the currently-followed balloon (highest the head can
    // point at; sticky while reachable; falls back to the most-overhead one).
    Target current(uint32_t nowMs);
    void   selectStep(int dir);             // browse next(+1)/prev(-1) (manual)
    void   autoSelect();                    // resume automatic best-reachable selection
}
