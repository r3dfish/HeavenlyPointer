// ============================================================================
//  Aircraft.cpp  -  see Aircraft.h
// ============================================================================
#include "Aircraft.h"
#include "config.h"
#include "ServoHead.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <math.h>
#include <string.h>

namespace Aircraft {
namespace {

constexpr int    MAX_PLANES = 40;
constexpr double R_EARTH = 6371.0;                 // km
constexpr double FT2KM   = 0.0003048;
constexpr double KT2KMS  = 0.514444 / 1000.0;      // knots -> km/s
constexpr double FPM2KMS = FT2KM / 60.0;           // ft/min -> km/s (vertical rate)
constexpr double DEG = M_PI / 180.0, R2D = 180.0 / M_PI;

struct Plane {
    char   hex[8];
    char   flight[10];
    double lat, lon, altKm;   // last reported position
    double gsKms;             // ground speed (km/s) - horizontal dead-reckoning
    double baroKms;           // vertical rate (km/s, +up) - altitude dead-reckoning
    double track;             // heading (deg)
    double az;                // azimuth at fetch time (for reach test)
    double el;                // elevation at fetch time (ranking key)
};
Plane    g_planes[MAX_PLANES];
int      g_count = 0;
char     s_selHex[8] = "";    // ID of the plane we're following (sticky across fetches)
int      s_selIdx = 0;
bool     s_manual = false;    // true once the user browses (prev/next) - respect their pick
double   s_lat = 0, s_lon = 0, s_altKm = 0;
int      s_radiusNm = AIRCRAFT_RADIUS_NM;
uint32_t s_fetchMs = 0;
int      s_lastCode = 0;      // last fetch result: HTTP status, or <0 sentinel (diagnostics)

double sind(double x) { return sin(x * DEG); }
double cosd(double x) { return cos(x * DEG); }
double atan2d(double y, double x) { return atan2(y, x) * R2D; }
double rev(double x) { x = fmod(x, 360.0); return x < 0 ? x + 360.0 : x; }

// Topocentric look-angle from the observer to (latA,lonA,altAKm) via ECEF->ENU
// on a spherical Earth (sub-km accuracy at aircraft ranges).
void lookAngle(double latA, double lonA, double altAKm,
               double& azDeg, double& elDeg, double& slantKm) {
    double clo = cosd(s_lon), slo = sind(s_lon), cla = cosd(s_lat), sla = sind(s_lat);
    double ro = R_EARTH + s_altKm, ra = R_EARTH + altAKm;
    double xo = ro * cla * clo, yo = ro * cla * slo, zo = ro * sla;
    double claA = cosd(latA), slaA = sind(latA), cloA = cosd(lonA), sloA = sind(lonA);
    double xa = ra * claA * cloA, ya = ra * claA * sloA, za = ra * slaA;
    double dx = xa - xo, dy = ya - yo, dz = za - zo;
    double E = -slo * dx + clo * dy;
    double N = -sla * clo * dx - sla * slo * dy + cla * dz;
    double U =  cla * clo * dx + cla * slo * dy + sla * dz;
    azDeg   = rev(atan2d(E, N));
    double horiz = sqrt(E * E + N * N);
    elDeg   = atan2d(U, horiz);
    slantKm = sqrt(dx * dx + dy * dy + dz * dz);
}

// Move (lat,lon) `distKm` along bearing `brg` on a sphere.
void moveAlong(double lat, double lon, double distKm, double brg, double& lat2, double& lon2) {
    double d = distKm / R_EARTH, la = lat * DEG, lo = lon * DEG, b = brg * DEG;
    double la2 = asin(sin(la) * cos(d) + cos(la) * sin(d) * cos(b));
    double lo2 = lo + atan2(sin(b) * sin(d) * cos(la), cos(d) - sin(la) * sin(la2));
    lat2 = la2 * R2D; lon2 = lo2 * R2D;
}

// Insert a plane keeping g_planes sorted by elevation (descending), top MAX.
void insertPlane(JsonObject a, double lat, double lon, double altKm, double az, double el) {
    int j;
    if (g_count < MAX_PLANES)               j = g_count++;
    else if (el > g_planes[g_count - 1].el) j = g_count - 1;   // bump the lowest
    else                                    return;
    Plane& p = g_planes[j];
    const char* hx = a["hex"] | "";
    strncpy(p.hex, hx, sizeof(p.hex) - 1); p.hex[sizeof(p.hex) - 1] = 0;
    const char* fl = a["flight"] | "";
    strncpy(p.flight, fl, sizeof(p.flight) - 1); p.flight[sizeof(p.flight) - 1] = 0;
    for (int k = (int)strlen(p.flight) - 1; k >= 0 && p.flight[k] == ' '; --k) p.flight[k] = 0;  // rtrim
    if (!p.flight[0]) strncpy(p.flight, "(no id)", sizeof(p.flight) - 1);
    p.lat = lat; p.lon = lon; p.altKm = altKm;
    p.gsKms   = ((double)(a["gs"] | 0.0)) * KT2KMS;
    p.baroKms = ((double)(a["baro_rate"] | 0.0)) * FPM2KMS;
    p.track   = a["track"] | 0.0;
    p.az = az; p.el = el;
    while (j > 0 && g_planes[j].el > g_planes[j - 1].el) {       // bubble up
        Plane tmp = g_planes[j]; g_planes[j] = g_planes[j - 1]; g_planes[j - 1] = tmp; j--;
    }
}

// Build a Target for plane i, dead-reckoned (position + altitude) to nowMs.
Target updatePlane(int i, uint32_t nowMs) {
    Target t;
    if (i < 0 || i >= g_count) return t;
    Plane& p = g_planes[i];
    // Signed delta: a blocking refresh sets s_fetchMs AFTER nowMs was captured, so
    // nowMs can lag it slightly. Unsigned subtraction would underflow to ~4.3e9 ms
    // and explode the dead-reckoning - cast to int32 and clamp to [0, one interval].
    double dt = (double)(int32_t)(nowMs - s_fetchMs) / 1000.0;   // seconds since fetch
    if (dt < 0)  dt = 0;
    if (dt > 30) dt = 30;                                        // never extrapolate too far
    double lat = p.lat, lon = p.lon;
    double dist = p.gsKms * dt;                                  // km flown since fetch
    if (dist > 0.001) moveAlong(p.lat, p.lon, dist, p.track, lat, lon);
    double altKm = p.altKm + p.baroKms * dt;                     // climb / descend over time
    if (altKm < 0) altKm = 0;
    double az, el, slant; lookAngle(lat, lon, altKm, az, el, slant);
    strncpy(t.name, p.flight, sizeof(t.name) - 1); t.name[sizeof(t.name) - 1] = 0;
    t.az = az; t.el = el; t.rangeKm = slant; t.altKm = altKm; t.velKms = p.gsKms;
    t.kind = 3;                                                  // aircraft
    t.valid = ServoHead::reachable((float)az, (float)el);
    return t;
}

bool reachable(const Plane& p) { return ServoHead::reachable((float)p.az, (float)p.el); }

// Choose which plane to follow after a refresh. Priority:
//   1. a manual pick (prev/next) - respected while that plane is still in the list;
//   2. otherwise PREFER a plane the head can actually point at: stay on the current
//      one while it stays reachable (no hopping), else switch to the highest-elevation
//      reachable plane (list is sorted by elevation, so the first reachable is it);
//   3. only when NOTHING is reachable, fall back to keeping the current plane (so the
//      HUD still shows it "out of reach"), or the most-overhead one.
// This keeps the head pointed at planes whenever any are within reach.
void selectAfterRefresh() {
    if (g_count == 0) { s_selIdx = 0; s_selHex[0] = 0; return; }

    int cur = -1;                                  // current sticky plane's new index
    if (s_selHex[0])
        for (int i = 0; i < g_count; ++i)
            if (!strcmp(g_planes[i].hex, s_selHex)) { cur = i; break; }

    if (s_manual) {                                // user browsed: honour it while it lasts
        if (cur >= 0) { s_selIdx = cur; return; }
        s_manual = false;                          // their plane left the area -> resume auto
    }

    int bestReach = -1;                            // highest-elevation reachable plane
    for (int i = 0; i < g_count; ++i)
        if (reachable(g_planes[i])) { bestReach = i; break; }

    if (cur >= 0 && reachable(g_planes[cur])) s_selIdx = cur;        // still pointable: stay put
    else if (bestReach >= 0)                  s_selIdx = bestReach;  // switch to a pointable plane
    else if (cur >= 0)                        s_selIdx = cur;        // none pointable: keep current
    else                                      s_selIdx = 0;          // else the most-overhead

    strncpy(s_selHex, g_planes[s_selIdx].hex, sizeof(s_selHex));
}

}  // anonymous namespace

void setSite(double lat, double lon, double altM) { s_lat = lat; s_lon = lon; s_altKm = altM / 1000.0; }
void setRadius(int nm) { if (nm < 2) nm = 2; if (nm > 80) nm = 80; s_radiusNm = nm; }  // cap payload size
int  count() { return g_count; }
int  currentIndex() { return s_selIdx; }
int  lastCode() { return s_lastCode; }
const char* nameAt(int i) { return (i >= 0 && i < g_count) ? g_planes[i].flight : "?"; }

// Browse to the next/prev plane (by elevation order) - sticks to that one, and
// marks the selection manual so auto-reselect won't override the user's choice.
void selectStep(int dir) {
    if (g_count <= 0) return;
    s_manual = true;
    s_selIdx = (((s_selIdx + dir) % g_count) + g_count) % g_count;
    strncpy(s_selHex, g_planes[s_selIdx].hex, sizeof(s_selHex));
}

// Drop back to automatic "best reachable" selection (called when (re)entering the
// aircraft category, so a stale manual pick from earlier doesn't stick). Re-pick
// straight away from the current list instead of waiting for the next fetch.
void autoSelect() { s_manual = false; selectAfterRefresh(); }

Target current(uint32_t nowMs) {
    Target cur = updatePlane(s_selIdx, nowMs);          // invalid Target if there are no planes
    if (s_manual || cur.valid) return cur;              // honour manual; stay while pointable (no hop)
    // The current plane isn't pointable RIGHT NOW (it dead-reckoned out of reach). Switch to
    // the highest-elevation plane the head can point at this instant - evaluated on LIVE
    // dead-reckoned angles, not the 10s-old fetch snapshot - so we keep aiming at planes as
    // they move in and out of reach between fetches.
    for (int i = 0; i < g_count; ++i) {
        Target t = updatePlane(i, nowMs);
        if (t.valid) {
            s_selIdx = i;
            strncpy(s_selHex, g_planes[i].hex, sizeof(s_selHex));
            return t;
        }
    }
    return cur;                                         // nothing pointable: keep showing current
}

int refresh() {
    if (WiFi.status() != WL_CONNECTED) { s_lastCode = -100; return -1; }
    char url[96];
    snprintf(url, sizeof(url), "https://api.airplanes.live/v2/point/%.4f/%.4f/%d",
             s_lat, s_lon, s_radiusNm);
    WiFiClientSecure client; client.setInsecure();
    HTTPClient http; http.setTimeout(8000);
    if (!http.begin(client, url)) { s_lastCode = -101; return -1; }
    http.setUserAgent("HeavenlyPointer/1.0");   // airplanes.live 403s default/empty UAs
    int code = http.GET();
    s_lastCode = code;
    if (code != HTTP_CODE_OK) { http.end(); return -1; }

    // Read the COMPLETE body before parsing. Deserializing straight off the TLS
    // stream intermittently failed mid-read (IncompleteInput) when records
    // arrived slowly; with ~140KB free heap a 20-40KB buffer is cheap + reliable.
    String payload = http.getString();
    http.end();
    if (payload.length() == 0) { s_lastCode = -201; return -1; }

    // Filter to just the fields we use so the parsed document stays small even
    // when a busy area returns 100+ aircraft.
    JsonDocument filter;
    filter["ac"][0]["hex"]       = true;
    filter["ac"][0]["flight"]    = true;
    filter["ac"][0]["lat"]       = true;
    filter["ac"][0]["lon"]       = true;
    filter["ac"][0]["alt_baro"]  = true;
    filter["ac"][0]["gs"]        = true;
    filter["ac"][0]["track"]     = true;
    filter["ac"][0]["baro_rate"] = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload,
                                               DeserializationOption::Filter(filter));
    if (err) { s_lastCode = -200 - (int)err.code(); return -1; }   // -204=NoMem -202=Incomplete -203=Invalid

    g_count = 0;
    for (JsonObject a : doc["ac"].as<JsonArray>()) {
        if (!a["lat"].is<float>() || !a["lon"].is<float>()) continue;
        JsonVariant alt = a["alt_baro"];
        if (!alt.is<int>() && !alt.is<float>()) continue;          // skip "ground"
        double lat = a["lat"], lon = a["lon"], altKm = ((double)alt) * FT2KM;
        double az, el, slant; lookAngle(lat, lon, altKm, az, el, slant);
        insertPlane(a, lat, lon, altKm, az, el);
    }
    s_fetchMs = millis();
    selectAfterRefresh();      // sticky + prefer a plane the head can actually point at
    return g_count;
}

}  // namespace Aircraft
