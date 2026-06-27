// ============================================================================
//  Ephem.h  -  Offline ephemeris: az/el for the Sun, Moon, planets, and a small
//  fixed catalog of bright stars + deep-sky objects.
//
//  Everything is computed from time + observer location (no network). Output is
//  topocentric look-angles (azimuth 0=N 90=E, elevation) - the same convention
//  the servo head + Sky (SGP4) use, so these targets drop straight into the
//  pointing pipeline. Accuracy is well under the head's own pointing error
//  (Sun/planets ~arcmin, Moon ~few arcmin incl. parallax, stars ~J2000).
//
//  Method: Paul Schlyter's planetary-position algorithm (uniform for Sun, Moon
//  and all planets), plus a standard RA/Dec -> horizon transform.
// ============================================================================
#pragma once
#include <Arduino.h>

namespace Ephem {

// Solar-system bodies (index order is stable - used by the UI/web pickers).
enum Body : uint8_t {
    SUN = 0, MOON, MERCURY, VENUS, MARS, JUPITER, SATURN, URANUS, NEPTUNE,
    BODY_COUNT
};
const char* bodyName(uint8_t b);

// Topocentric look-angles for a solar-system body at unix-UTC `utc`, observer
// latitude/longitude in degrees (east positive). distKm is filled for display.
void bodyAzEl(uint8_t body, time_t utc, double latDeg, double lonDeg,
              double& azDeg, double& elDeg, double& distKm);

// Fixed-object catalog (bright stars + deep-sky). Names + J2000 coordinates.
int         starCount();
const char* starName(int i);
float       starDistanceLy(int i);   // catalog distance in light-years
void        starAzEl(int i, time_t utc, double latDeg, double lonDeg,
                     double& azDeg, double& elDeg);

// Comet catalog (orbital elements; positions solved from Kepler/Barker each tick).
int         cometCount();
const char* cometName(int i);
void        cometAzEl(int i, time_t utc, double latDeg, double lonDeg,
                      double& azDeg, double& elDeg, double& distKm);

// Low-level: J2000 RA (degrees) / Dec (degrees) -> topocentric-ish az/el.
void raDecToAzEl(double raDeg, double decDeg, time_t utc, double latDeg, double lonDeg,
                 double& azDeg, double& elDeg);

// ---- Sun & Moon time-bound data -------------------------------------------
// Today's sunrise / sunset / solar-noon as unix-UTC for the observer. Returns
// false in polar day/night (the Sun never crosses the horizon that day); noon
// is still filled.
bool sunTimes(time_t utc, double latDeg, double lonDeg,
              time_t& riseUtc, time_t& setUtc, time_t& noonUtc);

// Moonrise / moonset (unix-UTC) for the day containing utc. 0 = no such event
// that UTC day (the Moon's rise/set drifts ~50 min later daily).
bool moonTimes(time_t utc, double latDeg, double lonDeg, time_t& riseUtc, time_t& setUtc);

// Moon illumination + named phase.
struct MoonPhase {
    double illum;        // illuminated fraction, 0 (new) .. 1 (full)
    double age;          // elongation from the Sun, degrees (0=new, 180=full)
    bool   waxing;       // true while waxing (age < 180)
    const char* name;    // "New Moon", "Waxing Crescent", ...
};
MoonPhase moonPhase(time_t utc);

}  // namespace Ephem
