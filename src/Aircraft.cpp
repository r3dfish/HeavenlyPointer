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
constexpr double DEG = M_PI / 180.0, R2D = 180.0 / M_PI;

struct Plane {
    char   flight[10];
    double lat, lon, altKm;   // last reported position
    double gsKms;             // ground speed (km/s) for dead-reckoning
    double track;             // heading (deg)
    double el;                // elevation at fetch time (ranking key)
};
Plane    g_planes[MAX_PLANES];
int      g_count = 0;
double   s_lat = 0, s_lon = 0, s_altKm = 0;
int      s_radiusNm = 40;
uint32_t s_fetchMs = 0;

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
void insertPlane(JsonObject a, double lat, double lon, double altKm, double el) {
    int j;
    if (g_count < MAX_PLANES)               j = g_count++;
    else if (el > g_planes[g_count - 1].el) j = g_count - 1;   // bump the lowest
    else                                    return;
    Plane& p = g_planes[j];
    const char* fl = a["flight"] | "";
    strncpy(p.flight, fl, sizeof(p.flight) - 1); p.flight[sizeof(p.flight) - 1] = 0;
    for (int k = (int)strlen(p.flight) - 1; k >= 0 && p.flight[k] == ' '; --k) p.flight[k] = 0;  // rtrim
    if (!p.flight[0]) strncpy(p.flight, "(no id)", sizeof(p.flight) - 1);
    p.lat = lat; p.lon = lon; p.altKm = altKm;
    p.gsKms = ((double)(a["gs"] | 0.0)) * KT2KMS;
    p.track = a["track"] | 0.0;
    p.el = el;
    while (j > 0 && g_planes[j].el > g_planes[j - 1].el) {       // bubble up
        Plane tmp = g_planes[j]; g_planes[j] = g_planes[j - 1]; g_planes[j - 1] = tmp; j--;
    }
}

}  // anonymous namespace

void setSite(double lat, double lon, double altM) { s_lat = lat; s_lon = lon; s_altKm = altM / 1000.0; }
void setRadius(int nm) { s_radiusNm = nm; }
int  count() { return g_count; }
const char* nameAt(int i) { return (i >= 0 && i < g_count) ? g_planes[i].flight : "?"; }

int refresh() {
    if (WiFi.status() != WL_CONNECTED) return -1;
    char url[96];
    snprintf(url, sizeof(url), "https://api.airplanes.live/v2/point/%.4f/%.4f/%d",
             s_lat, s_lon, s_radiusNm);
    WiFiClientSecure client; client.setInsecure();
    HTTPClient http; http.setTimeout(8000);
    if (!http.begin(client, url)) return -1;
    http.setUserAgent("HeavenlyPointer/1.0");   // airplanes.live 403s default/empty UAs
    int code = http.GET();
    if (code != HTTP_CODE_OK) { http.end(); return -1; }

    // Filter to just the fields we use so the parsed document stays small even
    // when a busy area returns 100+ aircraft.
    JsonDocument filter;
    filter["ac"][0]["flight"]   = true;
    filter["ac"][0]["lat"]      = true;
    filter["ac"][0]["lon"]      = true;
    filter["ac"][0]["alt_baro"] = true;
    filter["ac"][0]["gs"]       = true;
    filter["ac"][0]["track"]    = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(),
                                               DeserializationOption::Filter(filter));
    http.end();
    if (err) return -1;

    g_count = 0;
    for (JsonObject a : doc["ac"].as<JsonArray>()) {
        if (!a["lat"].is<float>() || !a["lon"].is<float>()) continue;
        JsonVariant alt = a["alt_baro"];
        if (!alt.is<int>() && !alt.is<float>()) continue;          // skip "ground"
        double lat = a["lat"], lon = a["lon"], altKm = ((double)alt) * FT2KM;
        double az, el, slant; lookAngle(lat, lon, altKm, az, el, slant);
        insertPlane(a, lat, lon, altKm, el);
    }
    s_fetchMs = millis();
    return g_count;
}

Target update(int i, uint32_t nowMs) {
    Target t;
    if (i < 0 || i >= g_count) return t;
    Plane& p = g_planes[i];
    double dt = (double)(nowMs - s_fetchMs) / 1000.0;             // seconds since fetch
    if (dt < 0) dt = 0;
    double lat = p.lat, lon = p.lon;
    double dist = p.gsKms * dt;                                    // km flown since fetch
    if (dist > 0.001) moveAlong(p.lat, p.lon, dist, p.track, lat, lon);
    double az, el, slant; lookAngle(lat, lon, p.altKm, az, el, slant);
    strncpy(t.name, p.flight, sizeof(t.name) - 1); t.name[sizeof(t.name) - 1] = 0;
    t.az = az; t.el = el; t.rangeKm = slant; t.altKm = p.altKm; t.velKms = p.gsKms;
    t.kind = 3;                                                    // aircraft
    t.valid = ServoHead::reachable((float)az, (float)el);
    return t;
}

}  // namespace Aircraft
