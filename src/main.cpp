// ============================================================================
//  HeavenlyPointer  -  Stack-chan satellite tracker
//
//  Flow:
//    BOOT -> (no creds) PROVISION -> CONNECT -> FETCH (time+location+TLEs)
//         -> (no facing) CALIBRATE -> TRACK  (forever)
//
//  Once TLEs + time are cached the tracker keeps working even if WiFi drops:
//  SGP4 propagation is fully local. WiFi is only needed to refresh the
//  catalog and re-sync the clock.
// ============================================================================
#include <M5Unified.h>
#include <M5StackChan.h>
#include <LittleFS.h>
#include <time.h>

#include "config.h"
#include "Settings.h"
#include "Net.h"
#include "Provision.h"
#include "Sky.h"
#include "ServoHead.h"
#include "ServoSetup.h"
#include "Compass.h"
#include "Wmm.h"
#include "UI.h"
#include "Status.h"
#include "WebControl.h"
#include "Ephem.h"
#include "Aircraft.h"
#include "Starlink.h"
#include "Balloon.h"

enum State { ST_PROVISION, ST_CONNECT, ST_FETCH, ST_CALIBRATE, ST_TRACK, ST_SLEEP };
static State state;

// Shared live state + web-UI request flags (declared extern in Status.h).
LiveStatus g_status;
bool       g_tleRefetchNeeded = false;
bool       g_relocateNeeded   = false;
bool       g_starlinkFetchNeeded = false;   // (re)download the Starlink train (heavy, web/lazy)
bool       g_sleepNow         = false;
bool       g_testMode         = false;
uint32_t   g_lastTestCmdMs    = 0;
bool       g_lowBattery       = false;
bool       g_stalled          = false;
bool       g_calibrateMagNeeded = false;
bool       g_applyHeadingNeeded = false;
int        g_geoStatus        = GEO_NONE;
String     g_geoCity;
HeadingState g_heading;

static int  s_lastLed = -1;    // last RGB-bar state pushed (-1 = force refresh)
static bool s_forceRedraw = false;   // request an immediate HUD redraw (e.g. on wake)
// Idle servo-power state: when no satellite is reachable we home the head once
// then cut torque (s_idleRelaxed) so the tilt motor isn't holding against
// gravity. Reset to 0 forces a fresh park->relax cycle on the next idle tick.
static uint32_t s_idleSince   = 0;
static bool     s_idleRelaxed = false;

// ---- target selection: what the head points at ----------------------------
// CAT_SAT_AUTO keeps the original behaviour (auto-track the best pass, with a
// next-pass countdown). The rest point at one chosen object via the offline
// ephemeris (Sun/Moon/planets/stars). Cycled on-screen: top-center tap changes
// category, top-corner taps step next/prev within it.
enum TargetCat : uint8_t { CAT_SAT_AUTO, CAT_SUN, CAT_MOON, CAT_PLANET, CAT_STAR, CAT_FAVORITE, CAT_AIRCRAFT, CAT_STARLINK, CAT_BALLOON, CAT_COMET, CAT_COUNT };
uint8_t g_targetCat = CAT_SAT_AUTO;        // extern in Status.h - the web picker writes it too
int     g_targetIdx = 0;                   // index within the category (planet #, star #)

// One-tap favorite satellites - editable from the web UI, persisted in settings
// as "Name|MATCH;Name|MATCH;...". MATCH is a UNIQUE catalog-name substring (ZARYA
// for the ISS, not "ISS" which also hits ISS (NAUKA)/OBJECT). A favorite is just
// satellite-auto mode locked to one sat via the Sky name filter, so it reuses the
// whole pipeline (tracking HUD + next-pass countdown). The sat must be in the
// loaded catalog (so its TLE is available).
struct Favorite { String name; String match; };
static const int FAV_MAX = 10;
static Favorite  g_favs[FAV_MAX];
static int       g_favN = 0;

static int parseFavorites(const String& s) {
    g_favN = 0;
    int start = 0;
    while (start < (int)s.length() && g_favN < FAV_MAX) {
        int semi = s.indexOf(';', start);
        String e = (semi < 0) ? s.substring(start) : s.substring(start, semi);
        int bar = e.indexOf('|');
        if (bar > 0) {
            g_favs[g_favN].name  = e.substring(0, bar);  g_favs[g_favN].name.trim();
            g_favs[g_favN].match = e.substring(bar + 1); g_favs[g_favN].match.trim();
            if (g_favs[g_favN].match.length()) g_favN++;
        }
        if (semi < 0) break;
        start = semi + 1;
    }
    return g_favN;
}
static void loadFavorites() {
    // Fall back to the built-in default whenever the saved list is empty OR
    // malformed (parses to zero valid entries) - so g_favN is never 0, which
    // also keeps targetStep()/targetCount() off a %0 path.
    if (parseFavorites(settings.favorites) == 0)
        parseFavorites("ISS|ZARYA;Tiangong|TIANHE;Hubble|HST");
}
int         favoriteCount()      { return g_favN; }
const char* favoriteName(int i)  { return (i >= 0 && i < g_favN) ? g_favs[i].name.c_str()  : "?"; }
const char* favoriteMatch(int i) { return (i >= 0 && i < g_favN) ? g_favs[i].match.c_str() : "";  }

// --------------------------------------------------------------------------
static uint32_t tleAgeSeconds(time_t now) {
    if (now == 0 || settings.tleFetchedAt == 0) return UINT32_MAX;
    if (now < (time_t)settings.tleFetchedAt)     return UINT32_MAX;
    return (uint32_t)(now - settings.tleFetchedAt);
}

// Recompute & cache magnetic declination for the current location/date, unless
// the user pinned it by hand. Offline (embedded WMM2025). Cheap.
static void refreshDeclination(time_t now) {
    if (settings.declinationManual || !settings.hasLocation) return;
    settings.declinationDeg =
        Wmm::declination((float)settings.lat, (float)settings.lon, 0.0f, Wmm::decimalYear(now));
}

// Set the head's forward bearing from the current heading settings. In AUTO
// mode this reads the magnetometer with the servos relaxed and the LEDs off
// (both sit next to the sensor), adds the WMM declination, and falls back to
// manual if the magnetometer read is poor. Updates g_heading for the web page.
static void applyForwardBearing() {
    g_heading.magPresent  = Compass::available();
    g_heading.declination = settings.declinationDeg;

    bool used = false;
    if (settings.headingSource == HEADING_AUTO && settings.magCalDone && Compass::available()) {
        ServoHead::relax();                  // silence the pan servo
        M5StackChan.showRgbColor(0, 0, 0);   // and the LEDs, both next to the sensor
        delay(120);
        float mh = 0, tilt = 0, q = 0;
        if (Compass::readHeading(&mh, &tilt, &q) && q >= 40.0f) {
            ServoHead::setForwardBearing(mh + settings.declinationDeg);  // magnetic -> true
            g_heading.autoActive  = true;
            g_heading.magHeading  = mh;
            g_heading.tilt        = tilt;
            g_heading.quality     = q;
            used = true;
        } else {
            g_heading.tilt = tilt; g_heading.quality = q;   // record why we fell back
        }
        s_lastLed = -1; s_forceRedraw = true;   // restore LEDs/HUD next tick
    }
    if (!used) {
        g_heading.autoActive = false;
        float b = (settings.manualHeadingDeg >= 0.0f) ? settings.manualHeadingDeg
                                                       : facingBearing(settings.facing);
        ServoHead::setForwardBearing(b);
    }
    g_heading.forwardTrue = ServoHead::forwardBearing();
}

// Interactive magnetometer calibration: relax the head, cut the LEDs, and ask
// the user to slowly rotate the device through a full turn while M5Unified's
// sphere fit accumulates. Persists offsets to NVS and re-applies the heading.
static void runCompassCalibration() {
    if (!Compass::available()) { UI::status("No magnetometer", TFT_RED); delay(1200); return; }
    ServoHead::relax();
    M5StackChan.showRgbColor(0, 0, 0);
    s_lastLed = -1;
    Compass::startCalibration();
    uint32_t start = millis();
    for (;;) {
        M5.update();
        WebControl::handle();                  // keep the browser responsive
        Compass::updateCalibration();
        float p = Compass::calProgress();
        UI::drawCompassCal(p);
        uint32_t el = millis() - start;
        if (M5.Touch.getCount()) { auto d = M5.Touch.getDetail(); if (d.wasPressed() && el > 2000) break; }
        if ((p >= (float)COMPASS_CAL_SECTORS / 12.0f && el > 6000) || el > 30000) break;
        delay(15);
    }
    // Only commit if the figure-8 actually covered enough of the sky. Otherwise
    // DON'T persist the half-baked sphere-fit (it would mispoint every pass) -
    // discard it, restore the prior offsets, and leave magCalDone untouched.
    bool ok = Compass::calProgress() >= (float)COMPASS_CAL_SECTORS / 12.0f;
    if (ok) {
        Compass::finishCalibration();
        settings.magCalDone = true;
        settings.save();
        UI::status("Compass calibrated", TFT_GREEN);
    } else {
        Compass::cancelCalibration();
        UI::status("Calibration incomplete", TFT_RED, "sweep further & retry");
    }
    delay(1200);
    applyForwardBearing();
    s_forceRedraw = true;
}

// Sync time + location, (re)download TLEs if missing/stale, load the catalog.
static void doFetch() {
    UI::status("Syncing UTC time...", TFT_YELLOW);
    Net::syncTime();

    // Learn the location the first time, and refresh the local-time offset on
    // every boot (unless the user pinned it by hand) so the clock auto-localises
    // even when the location was already saved from a previous run.
    if (!settings.hasLocation || !settings.tzManual) {
        bool needLoc = !settings.hasLocation;
        if (needLoc) UI::status("Finding location...", TFT_YELLOW);
        double la, lo, al; int off = 0; String city;
        if (Net::geolocate(la, lo, al, off, city)) {
            if (needLoc) {
                settings.lat = la; settings.lon = lo; settings.altM = al;
                settings.hasLocation = true;
            }
            if (!settings.tzManual) settings.tzOffsetMin = off / 60;
            settings.save();
            g_geoStatus = GEO_OK; g_geoCity = city;
        } else {
            g_geoStatus = GEO_FAIL;
        }
    }
    Sky::setSite(settings.lat, settings.lon, settings.altM);
    Aircraft::setSite(settings.lat, settings.lon, settings.altM);
    Starlink::setSite(settings.lat, settings.lon, settings.altM);
    Balloon::setSite(settings.lat, settings.lon, settings.altM);
    Sky::setMinElevation(settings.minElevation);
    Starlink::setMinElevation(settings.minElevation);
    Sky::setFilter(settings.filter);
    Sky::setOrbitClass(settings.orbitClass);
    ServoHead::setLimits(settings.panLimit, settings.minElevation, settings.maxElevation);

    time_t now = Net::nowUtc();
    bool stale = !LittleFS.exists(TLE_FILE_PATH) ||
                 tleAgeSeconds(now) > TLE_MAX_AGE_HOURS * 3600UL;
    if (stale) {
        UI::status("Downloading", TFT_YELLOW, "satellite data...");
        int n = Net::fetchTLEs(settings.tleGroup);
        if (n > 0 && now != 0) { settings.tleFetchedAt = now; settings.save(); }
    }

    int loaded = Sky::load();
    UI::status((String(loaded) + " satellites loaded").c_str(),
               loaded > 0 ? TFT_GREEN : TFT_RED);
    delay(1000);

    // Now that location + date are known, refresh declination and point the
    // head's "forward" using the chosen heading source.
    refreshDeclination(now);
    settings.save();
    applyForwardBearing();

    // WiFi is up here - bring up the browser control server.
    WebControl::begin();
}

// Can we track right now WITHOUT WiFi? Needs a cached TLE catalog, a known
// location, and a valid clock (restored from the battery-backed RTC on boot).
static bool offlineCapable() {
    return LittleFS.exists(TLE_FILE_PATH) && settings.hasLocation && Net::nowUtc() > 0;
}

// Offline start: use the cached TLEs + saved location + RTC clock, no WiFi.
// Returns false if there's nothing usable on disk (caller falls back online).
static bool doFetchOffline() {
    if (!LittleFS.exists(TLE_FILE_PATH)) return false;
    UI::status("Offline mode", TFT_CYAN, "using cached data");
    Sky::setSite(settings.lat, settings.lon, settings.altM);
    Aircraft::setSite(settings.lat, settings.lon, settings.altM);
    Starlink::setSite(settings.lat, settings.lon, settings.altM);
    Balloon::setSite(settings.lat, settings.lon, settings.altM);
    Sky::setMinElevation(settings.minElevation);
    Starlink::setMinElevation(settings.minElevation);
    Sky::setFilter(settings.filter);
    Sky::setOrbitClass(settings.orbitClass);
    ServoHead::setLimits(settings.panLimit, settings.minElevation, settings.maxElevation);
    int loaded = Sky::load();
    if (loaded == 0) {
        // File exists but is empty/corrupt: quarantine it so offlineCapable() stops
        // offering Offline mode (otherwise the button would just bounce us back here).
        LittleFS.remove(TLE_FILE_PATH);
        UI::status("Cached data unusable", TFT_RED, "connect to refresh");
        delay(1500);
        return false;
    }
    time_t now = Net::nowUtc();
    refreshDeclination(now);
    applyForwardBearing();
    UI::status((String(loaded) + " sats (offline)").c_str(), TFT_GREEN);
    delay(1200);
    return true;
    // No web server offline - there's no shared network to reach it on.
}

// Re-download the TLE catalog for the current group, then reload + re-apply
// tracking prefs. Blocking (a few seconds); the head holds position meanwhile.
static void refetchCatalog(time_t now) {
    if (!Net::isConnected()) return;
    UI::status("Updating catalog...", TFT_YELLOW);
    int n = Net::fetchTLEs(settings.tleGroup);
    if (n > 0 && now != 0) { settings.tleFetchedAt = now; settings.save(); }
    Sky::load();
    Sky::setMinElevation(settings.minElevation);
    Sky::setFilter(settings.filter);
    Sky::setOrbitClass(settings.orbitClass);
}

// Build a Target for the current non-satellite selection from the offline
// ephemeris. Fills az/el/name even when it isn't pointable, so the waiting
// screen can show where the object is. valid = the head can point at it now.
static Target ephemTarget(time_t now) {
    Target t;
    double az = 0, el = -90, dk = 0;
    const char* name = "?";
    switch (g_targetCat) {
        case CAT_SUN:    Ephem::bodyAzEl(Ephem::SUN,  now, settings.lat, settings.lon, az, el, dk); name = "Sun";  break;
        case CAT_MOON:   Ephem::bodyAzEl(Ephem::MOON, now, settings.lat, settings.lon, az, el, dk); name = "Moon"; break;
        case CAT_PLANET: { uint8_t b = Ephem::MERCURY + (uint8_t)g_targetIdx;
                           Ephem::bodyAzEl(b, now, settings.lat, settings.lon, az, el, dk); name = Ephem::bodyName(b); break; }
        case CAT_STAR:   Ephem::starAzEl(g_targetIdx, now, settings.lat, settings.lon, az, el);
                         dk = Ephem::starDistanceLy(g_targetIdx) * KM_PER_LY;   // ly -> km
                         name = Ephem::starName(g_targetIdx); break;
        case CAT_COMET:  Ephem::cometAzEl(g_targetIdx, now, settings.lat, settings.lon, az, el, dk);
                         name = Ephem::cometName(g_targetIdx); break;
        default: return t;
    }
    strncpy(t.name, name, sizeof(t.name) - 1); t.name[sizeof(t.name) - 1] = 0;
    t.az = az; t.el = el; t.rangeKm = dk;
    t.kind = (g_targetCat == CAT_STAR) ? 2 : (g_targetCat == CAT_COMET) ? 5 : 1;   // 1=body 2=star 5=comet
    t.valid = ServoHead::reachable((float)az, (float)el);   // reachable checks min-el + pan limits
    return t;
}

// Home the head once, then de-energize it (shared idle/relax behaviour).
static void idleRelaxStep(uint32_t ms) {
    if (s_idleSince == 0)                                   { s_idleSince = ms; s_idleRelaxed = false; ServoHead::park(); }
    else if (!s_idleRelaxed && ms - s_idleSince > 2500)    { ServoHead::relax(); s_idleRelaxed = true; }
}

// Selectable entries in the current category (for next/prev wrap-around).
static int targetCount() {
    switch (g_targetCat) {
        case CAT_PLANET:   return 7;                        // Mercury..Neptune
        case CAT_STAR:     return Ephem::starCount();
        case CAT_COMET:    return Ephem::cometCount();
        case CAT_FAVORITE: return g_favN;
        case CAT_AIRCRAFT: return Aircraft::count() > 0 ? Aircraft::count() : 1;
        case CAT_BALLOON:  return Balloon::count()  > 0 ? Balloon::count()  : 1;
        default:           return 1;                        // sat-auto / Sun / Moon / Starlink
    }
}
static const char* targetCatName(uint8_t c) {
    switch (c) { case CAT_SAT_AUTO: return "Satellites"; case CAT_SUN: return "Sun";
                 case CAT_MOON: return "Moon"; case CAT_PLANET: return "Planets";
                 case CAT_STAR: return "Stars/DSO"; case CAT_FAVORITE: return "Favorites";
                 case CAT_AIRCRAFT: return "Aircraft"; case CAT_STARLINK: return "Starlink train";
                 case CAT_BALLOON: return "Balloons"; case CAT_COMET: return "Comets";
                 default: return "Satellites"; }
}
// Make sure the Starlink train is ready when the user switches to it: load the
// cached train, and queue a (heavy) refetch if it's missing or >24h stale. When
// offline we just keep the cache (the refetch is gated on connectivity).
static void ensureStarlink() {
    if (Starlink::trainSize() == 0) Starlink::load();
    time_t now = Net::nowUtc();
    // Throttle: don't re-attempt within 5 min of the last try, so a failed or
    // "no fresh train" fetch doesn't re-download the ~95KB catalog on every
    // category re-entry.
    uint32_t la = Starlink::lastAttempt();
    if (la != 0 && now > (time_t)la && now - (time_t)la < 300) return;
    bool stale = (Starlink::fetchedAt() == 0) ||
                 (now > (time_t)Starlink::fetchedAt() &&
                  now - (time_t)Starlink::fetchedAt() > 24UL * 3600UL);
    if (Starlink::trainSize() == 0 || stale) g_starlinkFetchNeeded = true;
}
// Point the Sky name filter at the chosen favorite (so the satellite pipeline
// tracks + counts down to just that sat); restore the user's filter otherwise.
static void applyTargetFilter() {
    if (g_targetCat == CAT_FAVORITE && g_targetIdx < g_favN)
        Sky::setFilter(g_favs[g_targetIdx].match);
    else
        Sky::setFilter(settings.filter);
}
// Best entry in the current category to land on: the highest object the head can
// point at right now (so a category switch shows something visible instead of
// whatever sits at index 0). Falls back to the highest above the horizon, then 0.
static int targetBestIndex() {
    int n = targetCount();
    time_t now = Net::nowUtc();
    if (n <= 1 || now == 0) return 0;                      // Sun/Moon/sat: nothing to choose
    int bestReach = -1, bestUp = -1;
    double bestReachEl = -1e9, bestUpEl = -1e9;
    for (int i = 0; i < n; i++) {
        double az = 0, el = -90, dk = 0;
        if (g_targetCat == CAT_PLANET)     Ephem::bodyAzEl((uint8_t)(Ephem::MERCURY + i), now, settings.lat, settings.lon, az, el, dk);
        else if (g_targetCat == CAT_STAR)  Ephem::starAzEl(i, now, settings.lat, settings.lon, az, el);
        else if (g_targetCat == CAT_COMET) Ephem::cometAzEl(i, now, settings.lat, settings.lon, az, el, dk);
        else return 0;
        if (el > bestUpEl) { bestUpEl = el; bestUp = i; }
        if (ServoHead::reachable((float)az, (float)el) && el > bestReachEl) { bestReachEl = el; bestReach = i; }
    }
    if (bestReach >= 0)               return bestReach;    // prefer a pointable one
    if (bestUp >= 0 && bestUpEl > 0)  return bestUp;       // else the highest above the horizon
    return 0;
}

// Display / tap-cycle order of the categories (independent of their enum values,
// which stay fixed so the web kind-mapping + indices don't move). Keep this in sync
// with the web mode-button order in web_assets.h.
static const uint8_t kCatOrder[CAT_COUNT] = {
    CAT_SAT_AUTO, CAT_AIRCRAFT, CAT_STARLINK, CAT_PLANET, CAT_SUN,
    CAT_MOON, CAT_STAR, CAT_COMET, CAT_BALLOON, CAT_FAVORITE
};

// Top-center tap: advance to the next category in the display order above. Lands on
// the most-visible object in the new category rather than its first entry.
static void targetCycleCategory() {
    int pos = 0;
    for (int i = 0; i < CAT_COUNT; i++) if (kCatOrder[i] == g_targetCat) { pos = i; break; }
    g_targetCat = kCatOrder[(pos + 1) % CAT_COUNT];
    g_targetIdx = targetBestIndex();
    if (g_targetCat == CAT_AIRCRAFT) Aircraft::autoSelect();   // fresh entry: auto best-reachable
    if (g_targetCat == CAT_STARLINK) ensureStarlink();         // load/refresh the train
    if (g_targetCat == CAT_BALLOON)  { Balloon::begin(); Balloon::autoSelect(); }   // open APRS-IS
    applyTargetFilter();
    s_idleSince = 0;                                        // re-home for the new target
    s_forceRedraw = true;
}
// Top-corner tap: step within the current category.
static void targetStep(int dir) {
    if (g_targetCat == CAT_SAT_AUTO) { dir > 0 ? Sky::selectNext() : Sky::selectPrev(); return; }
    if (g_targetCat == CAT_AIRCRAFT) {                     // sticky selection lives in Aircraft
        Aircraft::selectStep(dir);
        g_targetIdx = Aircraft::currentIndex();
        s_idleSince = 0; s_forceRedraw = true;
        return;
    }
    if (g_targetCat == CAT_BALLOON) {
        Balloon::selectStep(dir);
        g_targetIdx = Balloon::currentIndex();
        s_idleSince = 0; s_forceRedraw = true;
        return;
    }
    int n = targetCount();
    if (n <= 0) return;                                    // guard %0 (e.g. empty favorites)
    g_targetIdx = (g_targetIdx + dir + n) % n;
    applyTargetFilter();                                   // favorites: re-point the filter
    s_idleSince = 0;
    s_forceRedraw = true;
}

// Web prev/next: same per-category stepping as the on-screen corner taps.
void stepTarget(int dir) { targetStep(dir); }

// Set the active target directly (used by the web picker). Clamps the index to
// the category. Declared in Status.h.
void setTarget(uint8_t cat, int idx) {
    g_targetCat = (cat <= CAT_COMET) ? cat : CAT_SAT_AUTO;
    int n = targetCount();
    // idx < 0 = "category button" with no specific item -> land on the most-visible
    // one (matches the on-screen category tap); else clamp the explicit index.
    g_targetIdx = (idx < 0) ? targetBestIndex()
                : (n > 0)   ? ((idx % n) + n) % n : 0;
    if (g_targetCat == CAT_AIRCRAFT) Aircraft::autoSelect();   // web picked Aircraft: auto best-reachable
    if (g_targetCat == CAT_STARLINK) ensureStarlink();         // web picked Starlink: load/refresh train
    if (g_targetCat == CAT_BALLOON)  { Balloon::begin(); Balloon::autoSelect(); }
    applyTargetFilter();
    s_idleSince   = 0;
    s_forceRedraw = true;
}

// Replace the favorites list (from the web UI), persist, and re-apply if we're
// currently on a favorite. Declared in Status.h.
void setFavorites(const String& serialized) {
    settings.favorites = serialized;
    settings.save();
    loadFavorites();
    if (g_targetCat == CAT_FAVORITE) {
        if (g_targetIdx >= g_favN) g_targetIdx = 0;
        applyTargetFilter();
        s_idleSince = 0;
        s_forceRedraw = true;
    }
}

// Aircraft target: refresh the nearby-planes list on a throttle (online only),
// then dead-reckon + look-angle the selected plane each tick (cheap).
static Target aircraftTick(uint32_t ms) {
    static uint32_t lastFetch = 0;
    if (Net::isConnected() && (lastFetch == 0 || ms - lastFetch > 10000UL)) {
        // The refresh blocks ~hundreds of ms. Mark it with a quick red LED flash
        // rather than a visible head/screen disruption - tracking stays on the
        // SAME plane across fetches (sticky), so the HUD + head don't jump.
        M5StackChan.showRgbColor(90, 0, 0);
        int r = Aircraft::refresh();
        // Only hold the 10s throttle on success; on failure retry in ~2s instead of
        // presenting up-to-10s-stale dead-reckoned planes as live telemetry.
        lastFetch = (r >= 0) ? ms : (ms >= 8000UL ? ms - 8000UL : 0);
        s_lastLed = -1;                            // RGB-bar logic restores green/red next tick
    }
    Target t = Aircraft::current(ms);              // may live-reselect to a pointable plane
    g_targetIdx = Aircraft::currentIndex();        // keep the web picker's index in sync
    return t;
}

// Balloons come from a persistent APRS-IS listener (pumped in loop()), so there's
// no fetch here - just pick the followed balloon and sync the picker index.
static Target balloonTick(uint32_t ms) {
    Balloon::begin();                              // idempotent: ensure the link is up
    Target t = Balloon::current(ms);
    g_targetIdx = Balloon::currentIndex();
    return t;
}

// One tracking iteration (called continuously while in ST_TRACK).
static void trackTick() {
    static uint32_t lastTrack = 0, lastServo = 0, lastFetchAttempt = 0, nextPassMs = 0;
    static uint32_t lastPowerCheck = 0, s_stallSince = 0, s_cooldownStart = 0;
    static bool     s_stallCooldown = false;
    static float    s_prevActP = 0, s_prevActT = 0;
    static int      s_warnScreen = 0;            // 0 none, 1 low-batt, 2 stall (draw-once dedup)
    static Sky::NextPass nextPass;

    if (g_testMode) {                        // manual motor test - tracking paused
        static uint32_t lastTestDraw = 0;
        uint32_t tms = millis();
        if (tms - lastTestDraw > 250) {
            lastTestDraw = tms;
            UI::drawTest(ServoHead::panAngle(), ServoHead::tiltAngle(),
                         ServoHead::readPan(), ServoHead::readTilt());
        }
        // Guard A: if you leave test mode holding a pose and walk away, cut the
        // torque after a while so a servo isn't held against gravity forever.
        static uint32_t lastSeenCmd = 0; static bool testRelaxed = false;
        if (g_lastTestCmdMs != lastSeenCmd) { lastSeenCmd = g_lastTestCmdMs; testRelaxed = false; }
        if (!testRelaxed && tms - g_lastTestCmdMs > TEST_IDLE_RELAX_MS) {
            ServoHead::relax(); testRelaxed = true;
        }
        g_status.tracking = false;
        s_idleSince = 0;                     // on test exit, re-run the park->relax cycle
        return;                              // servos are driven by the web /test handler
    }

    // Re-point the next-pass search when the target changes, so a favorite /
    // category switch counts down to the NEW object rather than a stale one.
    static uint8_t s_lastCat = 255; static int s_lastIdx = -1;
    if (g_targetCat != s_lastCat || g_targetIdx != s_lastIdx) {
        s_lastCat = g_targetCat; s_lastIdx = g_targetIdx;
        nextPass.valid = false; nextPassMs = 0; s_forceRedraw = true;
    }

    time_t now = Net::nowUtc();

    if (now == 0) {                       // clock not set yet -> try NTP
        UI::status("Waiting for time...", TFT_YELLOW);
        if (Net::isConnected()) Net::syncTime();
        delay(500);
        return;
    }

    uint32_t ms = millis();

    // --- requests from the web UI -----------------------------------------
    if (g_relocateNeeded) {
        g_relocateNeeded = false;
        double la, lo, al; int off = 0; String city;
        if (Net::isConnected() && Net::geolocate(la, lo, al, off, city)) {
            settings.lat = la; settings.lon = lo; settings.altM = al;
            settings.hasLocation = true;
            settings.tzOffsetMin = off / 60;
            settings.tzManual = false;          // auto-locate re-enables auto tz
            settings.save();
            Sky::setSite(la, lo, al);
            Aircraft::setSite(la, lo, al);
            Starlink::setSite(la, lo, al);
            Balloon::setSite(la, lo, al);
            g_geoStatus = GEO_OK; g_geoCity = city;
        } else {
            g_geoStatus = GEO_FAIL;
        }
    }
    if (g_tleRefetchNeeded) {
        g_tleRefetchNeeded = false;
        refetchCatalog(now);
        lastFetchAttempt = ms;
    }
    // Heavy Starlink-train download (~95KB last-30-days). Done here (not in the tap
    // handler) with a status screen; the head holds position meanwhile.
    if (g_starlinkFetchNeeded && Net::isConnected()) {
        g_starlinkFetchNeeded = false;
        UI::status("Loading Starlink train", TFT_CYAN, "scanning recent launches...");
        int n = Starlink::fetch();
        UI::status(n > 0 ? (String(n) + "-sat train loaded").c_str()
                         : (n == 0 ? "no fresh train right now" : "train download failed"),
                   n > 0 ? TFT_GREEN : TFT_RED);
        delay(900);
        s_forceRedraw = true;
    }
    // Opportunistic refresh when the catalog is stale - throttled to every
    // 5 min so a failing download doesn't hammer Celestrak (or block the loop)
    // on every iteration.
    else if (Net::isConnected() && tleAgeSeconds(now) > TLE_MAX_AGE_HOURS * 3600UL
             && ms - lastFetchAttempt > 300000UL) {
        refetchCatalog(now);
        lastFetchAttempt = ms;
    }

    // Recompute the tracking solution at TRACK_INTERVAL_MS (or right after wake).
    if (s_forceRedraw || ms - lastTrack >= TRACK_INTERVAL_MS) {
        s_forceRedraw = false;
        lastTrack = ms;
        // Satellites (auto or a favorite) come from SGP4; the rest from the
        // offline ephemeris.
        bool satMode = (g_targetCat == CAT_SAT_AUTO || g_targetCat == CAT_FAVORITE);
        bool aircraftMode = (g_targetCat == CAT_AIRCRAFT);
        bool starlinkMode = (g_targetCat == CAT_STARLINK);
        bool balloonMode  = (g_targetCat == CAT_BALLOON);
        Target t = satMode      ? Sky::update(now)
                 : aircraftMode ? aircraftTick(ms)
                 : starlinkMode ? Starlink::update(now)
                 : balloonMode  ? balloonTick(ms)
                 :                ephemTarget(now);

        g_status.satCount = starlinkMode ? Starlink::trainSize() : Sky::count();
        g_status.utc      = now;

        // Guard C: don't hold the servos against gravity on a draining battery
        // (the condition that amplified the original burnout). Checked ~10s.
        if (ms - lastPowerCheck > 10000) {
            lastPowerCheck = ms;
            int  lvl = M5.Power.getBatteryLevel();
            bool charging    = (M5.Power.isCharging() == m5::Power_Class::is_charging);
            bool discharging = (M5.Power.isCharging() == m5::Power_Class::is_discharging);
            // Latched with hysteresis: trip below the floor while discharging, and
            // only clear once plugged in AND back above floor+8%. Without the latch,
            // relaxing the head unloads the cell, % springs back over the floor, and
            // the guard re-energizes the servo it just protected -> oscillation.
            if (!g_lowBattery) {
                if (discharging && lvl >= 0 && lvl < LOW_BATT_PCT) g_lowBattery = true;
            } else if (charging && lvl >= LOW_BATT_PCT + 8) {
                g_lowBattery = false;
            }
        }

        if (g_lowBattery) {                    // battery low + unplugged -> go limp
            ServoHead::relax();
            g_status.tracking = false; g_status.name[0] = 0; g_status.hasNext = false;
            g_stalled = false;
            s_idleSince = 0;
            if (s_warnScreen != 1) { UI::status("Low battery", TFT_RED, "plug in to track"); s_warnScreen = 1; }
        } else if (t.valid && s_stallCooldown &&
                   (uint32_t)(ms - s_cooldownStart) < STALL_COOLDOWN_MS) {
            // Stall cooldown: a recent aim couldn't reach target (likely a jam) -
            // stay limp instead of grinding into the stop.
            ServoHead::relax();
            g_status.tracking = false;
            if (s_warnScreen != 2) { UI::status("Servo stall", TFT_RED, "check calibration"); s_warnScreen = 2; }
        } else if (t.valid) {                   // valid => reachable (within az/el limits)
            s_warnScreen = 0;
            s_stallCooldown = false;            // cooldown elapsed / inactive -> resume tracking
            ServoHead::aimAt((float)t.az, (float)t.el);
            s_idleSince       = 0;             // left idle: re-home/relax on next gap
            g_status.tracking = true;
            g_status.hasNext  = false;
            nextPass.valid    = false;         // recompute next time we're parked
            strncpy(g_status.name, t.name, sizeof(g_status.name) - 1);
            g_status.name[sizeof(g_status.name) - 1] = 0;
            g_status.az = t.az; g_status.el = t.el;
            g_status.rangeKm = t.rangeKm; g_status.altKm = t.altKm; g_status.velKms = t.velKms;
            g_status.subLat = t.subLat; g_status.subLon = t.subLon; g_status.vis = t.vis;
            UI::drawTracking(t, ServoHead::panAngle(), ServoHead::tiltAngle(),
                             ServoHead::inRange(), now, g_status.satCount);

            // Guard B: if the head can't reach the commanded angle AND isn't
            // moving, it's jammed/stalled - cut torque before stall current
            // cooks the servo, then cool down before retrying.
            float actP = ServoHead::readPan(), actT = ServoHead::readTilt();
            // Per-axis: pair each axis's OWN gap with its OWN motion. A jammed tilt
            // fighting gravity must trip even while pan slews across the pass - a
            // shared OR-gap / AND-stuck let a moving pan mask a stalled tilt, the
            // exact burnout case this guard exists to catch.
            bool panStall  = fabsf(ServoHead::panAngle()  - actP) > STALL_GAP_DEG &&
                             fabsf(actP - s_prevActP) < STALL_MOVE_DEG;
            bool tiltStall = fabsf(ServoHead::tiltAngle() - actT) > STALL_GAP_DEG &&
                             fabsf(actT - s_prevActT) < STALL_MOVE_DEG;
            s_prevActP = actP; s_prevActT = actT;
            if (panStall || tiltStall) {
                if (s_stallSince == 0) s_stallSince = ms;
                else if (ms - s_stallSince > STALL_HOLD_MS) {
                    ServoHead::relax();
                    s_stallCooldown = true; s_cooldownStart = ms;  // rollover-safe elapsed test
                    s_stallSince = 0;
                    g_stalled = true;
                }
            } else { s_stallSince = 0; g_stalled = false; }
        } else {
            // Not pointable right now. Idle the head (home once, then go limp so
            // the tilt motor isn't held against gravity), then show the right
            // waiting screen for the selected source.
            s_warnScreen = 0;
            g_stalled = false;
            idleRelaxStep(ms);
            g_status.tracking = false;

            if (satMode) {
                g_status.name[0] = 0;
                // computeNextPass is heavy (SGP4 over the whole catalog), so THROTTLE it:
                // first run, when the reachable AOS arrives, or every 60 s. Never every
                // tick - even when nothing is reachable (that's what pegged the loop).
                bool aosArrived = nextPass.valid && now >= nextPass.aosUnix;
                if (nextPassMs == 0 ||
                    (aosArrived && ms - nextPassMs > 5000UL) ||   // min 5 s apart: can't peg the loop
                    ms - nextPassMs > 60000UL) {
                    nextPass = Sky::computeNextPass(now);
                    nextPassMs = ms;
                }
                // hasNext = a REACHABLE pass to count down to. nextName/nextInReach are
                // set regardless so the empty state can say "out of reach" vs "no passes".
                g_status.hasNext     = nextPass.valid;
                g_status.nextInReach = nextPass.inReach;
                strncpy(g_status.nextName, nextPass.name, sizeof(g_status.nextName) - 1);
                g_status.nextName[sizeof(g_status.nextName) - 1] = 0;
                if (nextPass.valid) g_status.nextAos = nextPass.aosUnix;
                const char* tname = (g_targetCat == CAT_FAVORITE && g_targetIdx < g_favN)
                                    ? g_favs[g_targetIdx].name.c_str() : "";
                UI::drawSearching(now, g_status.satCount, nextPass, targetCatName(g_targetCat), tname);
            } else if (aircraftMode) {
                // Aircraft: either none nearby (scanning) or the chosen one is
                // below the horizon / out of reach.
                g_status.hasNext = false;
                strncpy(g_status.name, t.name, sizeof(g_status.name) - 1);
                g_status.name[sizeof(g_status.name) - 1] = 0;
                g_status.az = t.az; g_status.el = t.el;
                // Refresh telemetry even while waiting (out of reach) so the HUD's
                // altitude/speed/distance stay live instead of showing stale values.
                g_status.rangeKm = t.rangeKm; g_status.altKm = t.altKm; g_status.velKms = t.velKms;
                if (Aircraft::count() == 0)
                    UI::drawTargetWait("Aircraft", Net::isConnected() ? "scanning the skies..." : "needs WiFi",
                                       0.0f, -99.0f, (float)settings.minElevation, now, 3);
                else
                    UI::drawTargetWait("Aircraft", t.name, (float)t.az, (float)t.el,
                                       (float)settings.minElevation, now, 3);
            } else if (balloonMode) {
                // Balloons: none heard yet (still listening on APRS-IS) or the
                // chosen one is below the horizon / out of reach.
                g_status.hasNext = false;
                strncpy(g_status.name, t.name, sizeof(g_status.name) - 1);
                g_status.name[sizeof(g_status.name) - 1] = 0;
                g_status.az = t.az; g_status.el = t.el;
                g_status.rangeKm = t.rangeKm; g_status.altKm = t.altKm; g_status.velKms = t.velKms;
                if (Balloon::count() == 0)
                    UI::drawTargetWait("Balloons",
                                       !Net::isConnected() ? "needs WiFi"
                                       : Balloon::listening() ? "listening on APRS-IS..." : "connecting to APRS-IS...",
                                       0.0f, -99.0f, (float)settings.minElevation, now, 4);
                else
                    UI::drawTargetWait("Balloons", t.name, (float)t.az, (float)t.el,
                                       (float)settings.minElevation, now, 4);
            } else if (starlinkMode) {
                // Starlink train: count down to its next pass (like satellites, but
                // over just the train), or say so if there's no fresh train loaded.
                g_status.name[0] = 0;
                if (Starlink::trainSize() == 0) {
                    g_status.hasNext = false;
                    UI::drawTargetWait("Starlink train",
                                       Net::isConnected() ? "no fresh train right now" : "needs WiFi",
                                       0.0f, -99.0f, (float)settings.minElevation, now, 0);
                } else {
                    bool aosArrived = nextPass.valid && now >= nextPass.aosUnix;
                    if (nextPassMs == 0 ||
                        (aosArrived && ms - nextPassMs > 5000UL) ||
                        ms - nextPassMs > 60000UL) {
                        nextPass = Starlink::nextPass(now);
                        nextPassMs = ms;
                    }
                    g_status.hasNext     = nextPass.valid;
                    g_status.nextInReach = nextPass.inReach;
                    strncpy(g_status.nextName, nextPass.name, sizeof(g_status.nextName) - 1);
                    g_status.nextName[sizeof(g_status.nextName) - 1] = 0;
                    if (nextPass.valid) g_status.nextAos = nextPass.aosUnix;
                    UI::drawSearching(now, Starlink::trainSize(), nextPass, "Starlink train", "");
                }
            } else {
                // A chosen celestial object that's below the horizon or out of the
                // head's reach: show where it is and why it can't be pointed at.
                g_status.hasNext = false;
                strncpy(g_status.name, t.name, sizeof(g_status.name) - 1);
                g_status.name[sizeof(g_status.name) - 1] = 0;
                g_status.az = t.az; g_status.el = t.el;
                UI::drawTargetWait(targetCatName(g_targetCat), t.name,
                                   (float)t.az, (float)t.el, (float)settings.minElevation, now, t.kind);
            }
        }
        // Servo readout reflects the command just issued (aim or park).
        g_status.pan     = ServoHead::panAngle();
        g_status.tilt    = ServoHead::tiltAngle();
        g_status.inRange = ServoHead::inRange();

        // RGB bars: green while tracking, red while waiting (off if disabled).
        // Only push to the LEDs when the state changes.
        int wantLed = !settings.ledBars ? 0 : (g_status.tracking ? 1 : 2);
        if (wantLed != s_lastLed) {
            s_lastLed = wantLed;
            if      (wantLed == 1) M5StackChan.showRgbColor(0, 80, 0);   // green
            else if (wantLed == 2) M5StackChan.showRgbColor(90, 0, 0);   // red
            else                   M5StackChan.showRgbColor(0, 0, 0);    // off
        }
    }

    // Smooth the servos faster than the 1 Hz solution.
    if (ms - lastServo >= 20) { lastServo = ms; ServoHead::tick(); }
}

// --- Sleep / quiet hours --------------------------------------------------
static void enterSleep() {
    ServoHead::relax();                      // cut servo torque - no holding current while asleep
    M5StackChan.showRgbColor(0, 0, 0);       // LEDs off
    M5.Display.fillScreen(TFT_BLACK);
    M5.Display.setBrightness(0);             // screen off
    g_status.tracking = false;
    g_status.hasNext  = false;
    s_lastLed = 0;
    state = ST_SLEEP;
}

static void exitSleep() {
    M5.Display.setBrightness(SCREEN_BRIGHTNESS);
    s_lastLed = -1;                          // force LED refresh
    s_forceRedraw = true;                    // redraw the HUD immediately, not in up to 1 s
    s_idleSince = 0;                          // re-home once on wake, then relax if still idle
    state = ST_TRACK;
}

// Flip g_sleepNow at the edges of the configured local-time window. The manual
// SLEEP/WAKE button writes the same flag, so a manual wake holds until the next
// window edge, when the schedule takes over again.
static void updateSleepSchedule(time_t now) {
    static bool prevIn = false, first = true;
    if (now == 0) return;

    bool in = false;
    if (settings.sleepSchedule && settings.sleepStartMin != settings.sleepEndMin) {
        long lsec = (long)((now + (time_t)settings.tzOffsetMin * 60) % 86400);
        if (lsec < 0) lsec += 86400;
        int m = (int)(lsec / 60);
        int s = settings.sleepStartMin, e = settings.sleepEndMin;
        in = (s < e) ? (m >= s && m < e) : (m >= s || m < e);   // handles midnight wrap
    }

    if (first)            { if (settings.sleepSchedule) g_sleepNow = in; first = false; }
    else if (in != prevIn){ g_sleepNow = in; }
    prevIn = in;
}

// --------------------------------------------------------------------------
void setup() {
    // Brings up M5Unified AND the Stack-chan body: powers the servo rail via the
    // IO expander, initialises the serial-bus servos, touch panel and RGB LEDs.
    M5StackChan.begin();
    UI::begin();
    UI::splash("Heavenly", "Pointer", "satellite tracker");

    // One-time servo ID tool (requested from the web). Borrows the bus and
    // reboots when done; never returns. Runs here so the servo rail is powered.
    if (ServoSetup::pending()) ServoSetup::run();

    if (!LittleFS.begin(true)) {           // format on first boot if needed
        UI::status("Filesystem error", TFT_RED);
        delay(2000);
    }

    settings.load();
    loadFavorites();                       // parse the one-tap favorites list
    Aircraft::setRadius(settings.aircraftRadius);
    ServoHead::begin();                    // parks the head
    Compass::begin();                      // magnetometer (loads stored offsets)
    applyForwardBearing();                 // forward bearing from manual/auto heading (cached declination)
    ServoHead::setLimits(settings.panLimit, settings.minElevation, settings.maxElevation);

    delay(700);
    state = settings.hasWifi() ? ST_CONNECT : ST_PROVISION;
}

// 4 rapid taps in a row -> true (then resets). Drives the standby/wake gesture.
static bool quadTap() {
    static uint32_t lastMs = 0;
    static int streak = 0;
    uint32_t now = millis();
    streak = (now - lastMs <= QUAD_TAP_GAP_MS) ? streak + 1 : 1;
    lastMs = now;
    if (streak >= 4) { streak = 0; return true; }
    return false;
}

void loop() {
    M5.update();
    WebControl::handle();          // serve browser requests (no-op until started)
    Balloon::service(g_targetCat == CAT_BALLOON);   // pump APRS-IS; only (re)connect on its screen

    // Hold the bottom button ~3 s to wipe config & re-provision.
    if (M5.BtnA.pressedFor(3000)) {
        UI::status("Factory reset...", TFT_RED);
        settings.factoryReset();
        LittleFS.remove(TLE_FILE_PATH);
        delay(800);
        ESP.restart();
    }

    // Magnetometer calibration / heading re-apply requested from the web UI.
    if (g_calibrateMagNeeded && state == ST_TRACK && !g_testMode && !g_sleepNow) {
        g_calibrateMagNeeded = false;
        runCompassCalibration();
    }
    if (g_applyHeadingNeeded && state == ST_TRACK && !g_testMode) {
        g_applyHeadingNeeded = false;
        refreshDeclination(Net::nowUtc());
        applyForwardBearing();
        s_forceRedraw = true;
    }

    // Schedule drives auto-sleep at the window edges (not while motor-testing).
    if (!g_testMode && (state == ST_TRACK || state == ST_SLEEP)) updateSleepSchedule(Net::nowUtc());

    // Touch: top-corner taps browse prev/next while tracking; a quadruple-tap
    // anywhere else toggles standby (and a quadruple-tap wakes it back up).
    if ((state == ST_TRACK || state == ST_SLEEP) && !g_testMode && M5.Touch.getCount()) {
        auto d = M5.Touch.getDetail();
        if (d.wasPressed()) {
            // Count EVERY tap toward the standby gesture - including one that lands on
            // the top browse strip - so a stray strip tap doesn't cost an extra tap
            // (the reason it took 5 taps to sleep but only 4 to wake). Four quick taps
            // anywhere toggle standby; any other top-strip tap browses the category.
            if (quadTap()) {
                g_sleepNow = !g_sleepNow;                    // 4 quick taps anywhere: sleep <-> wake
            } else if (state == ST_TRACK && d.y < 44) {
                if (d.x < 70)       targetStep(-1);          // top-left:  prev item
                else if (d.x > 250) targetStep(+1);          // top-right: next item
                else                targetCycleCategory();   // top-center: category
            }
        }
    }

    switch (state) {
        case ST_PROVISION:
            // Show the "Offline mode" option only when we can actually run on
            // cached data. run() returns true if the user chose offline.
            if (Provision::run(offlineCapable())) {
                if (doFetchOffline()) state = settings.hasFacing ? ST_TRACK : ST_CALIBRATE;
                else                  state = ST_CONNECT;     // nothing cached -> need WiFi
            } else {
                state = ST_CONNECT;
            }
            break;

        case ST_CONNECT:
            UI::status("Connecting to WiFi...", TFT_YELLOW);
            if (Net::connect(settings.ssid, settings.pass)) {
                state = ST_FETCH;
            } else {
                // KEEP the saved creds (so it reconnects back home) - just fall
                // back to setup, where Offline mode is offered if data is cached.
                UI::status("WiFi unavailable", TFT_RED, "choose setup or offline");
                delay(1500);
                state = ST_PROVISION;
            }
            break;

        case ST_FETCH:
            doFetch();
            state = settings.hasFacing ? ST_TRACK : ST_CALIBRATE;
            break;

        case ST_CALIBRATE: {
            Facing f = UI::askFacing();
            settings.facing = f; settings.hasFacing = true; settings.save();
            ServoHead::setFacing(f);
            state = ST_TRACK;
            break;
        }

        case ST_TRACK:
            if (!g_testMode && g_sleepNow) enterSleep();   // test mode overrides sleep
            else                           trackTick();     // handles tracking or test screen
            break;

        case ST_SLEEP:
            // Stay dark/parked; the web server keeps running so WAKE NOW works.
            if (!g_sleepNow) exitSleep();
            break;
    }
}
