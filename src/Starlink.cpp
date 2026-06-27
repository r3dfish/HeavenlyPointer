// ============================================================================
//  Starlink.cpp  -  see Starlink.h
// ============================================================================
#include "Starlink.h"
#include "config.h"
#include "Net.h"
#include "ServoHead.h"
#include <LittleFS.h>
#include <Sgp4.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <math.h>
#include <ctype.h>

namespace Starlink {
namespace {

// ---- tunables --------------------------------------------------------------
constexpr int    MAX_TRAIN   = 64;     // a launch is ~20-60 sats
constexpr double FRESH_ALT   = 450.0;  // km; keep pre-raise sats (operational ~550)
constexpr double MIN_ALT     = 220.0;  // km; below this it's a decaying batch, not a fresh train
constexpr int    MIN_TRAIN   = 8;      // members for a confident "train" pick
constexpr int    MIN_FALLBACK= 4;      // members to report a (smaller) train at all
constexpr double RAAN_TOL    = 6.0;    // deg; cluster width around the plane
constexpr int    NBIN        = 36;     // RAAN histogram bins (10 deg each)
constexpr double MU_EARTH    = 398600.4418;   // km^3/s^2
constexpr double RE_EARTH    = 6378.137;      // km
constexpr double DEG2RAD     = 0.017453292519943295;
constexpr double RAD2DEG     = 57.29577951308232;
// (TWO_PI comes from Arduino.h)
#define STARLINK_FILE "/starlink.txt"          // cached train (3 lines/sat)
#define STARLINK_RAW  "/sl_raw.txt"            // transient: all fresh Starlinks

struct TleEntry { char name[28]; char l1[74]; char l2[74]; float mm; };
TleEntry s_cat[MAX_TRAIN];
int      s_count = 0;
float    s_inc   = 0;
double   s_altKm = 0;
int      s_lead  = -1;
uint32_t s_fetchedAt  = 0;   // last SUCCESSFUL fetch (for 24h staleness)
uint32_t s_lastAttempt = 0;  // last fetch ATTEMPT, any outcome (to throttle retries)

double   s_lat = 0, s_lon = 0, s_altM = 0;
float    s_minEl = 0;
Sgp4     s_sat;

bool ciHas(const char* hay, const char* needleUpper) {
    for (; *hay; ++hay) {
        const char* h = hay; const char* n = needleUpper;
        while (*h && *n && toupper((unsigned char)*h) == (unsigned char)*n) { ++h; ++n; }
        if (!*n) return true;
    }
    return false;
}
double altFromMM(double mm) {
    double n = mm * TWO_PI / 86400.0;
    if (n < 1e-9) return 0;
    return cbrt(MU_EARTH / (n * n)) - RE_EARTH;
}
double circDist(double a, double b) { double d = fabs(a - b); return d > 180 ? 360 - d : d; }

void addEntry(const String& name, const String& l1, const String& l2) {
    if (s_count >= MAX_TRAIN) return;
    TleEntry& e = s_cat[s_count];
    strncpy(e.name, name.c_str(), sizeof(e.name) - 1); e.name[sizeof(e.name) - 1] = 0;
    strncpy(e.l1,   l1.c_str(),   sizeof(e.l1)   - 1); e.l1[sizeof(e.l1)   - 1] = 0;
    strncpy(e.l2,   l2.c_str(),   sizeof(e.l2)   - 1); e.l2[sizeof(e.l2)   - 1] = 0;
    e.mm = l2.substring(52, 63).toFloat();
    s_count++;
}

// After the train is loaded, cache a representative altitude + inclination.
void summarize() {
    s_altKm = 0; s_inc = 0;
    if (s_count == 0) return;
    double sa = 0;
    for (int i = 0; i < s_count; i++) sa += altFromMM(s_cat[i].mm);
    s_altKm = sa / s_count;
    s_inc = String(s_cat[0].l2).substring(8, 16).toFloat();
}

// Propagate train member i to `now` and fill a Target (mirrors Sky).
Target computeTarget(int i, time_t now) {
    Target t;
    if (i < 0 || i >= s_count) return t;
    TleEntry& e = s_cat[i];
    s_sat.init(e.name, e.l1, e.l2);
    s_sat.findsat((unsigned long)now);
    strncpy(t.name, e.name, sizeof(t.name) - 1);
    t.az = s_sat.satAz; t.el = s_sat.satEl; t.rangeKm = s_sat.satDist;
    t.subLat = s_sat.satLat; t.subLon = s_sat.satLon; t.altKm = s_sat.satAlt; t.vis = s_sat.satVis;
    double r = RE_EARTH + max(1.0, t.altKm);
    double n = e.mm * TWO_PI / 86400.0;
    double a = (n > 1e-9) ? cbrt(MU_EARTH / (n * n)) : r;
    double term = 2.0 / r - 1.0 / a;
    t.velKms = sqrt(MU_EARTH * (term > 0.0 ? term : 1.0 / r));
    t.valid = true;
    return t;
}

double firstReachableJd(double jdStart, double jdStop, double jdNow) {
    if (jdStart < jdNow) jdStart = jdNow;
    const double stepJd = 20.0 / 86400.0;
    for (double jd = jdStart; jd <= jdStop + 1e-9; jd += stepJd) {
        unsigned long ut = (unsigned long)((jd - 2440587.5) * 86400.0);
        s_sat.findsat(ut);
        if (ServoHead::reachable(s_sat.satAz, s_sat.satEl)) return jd;
    }
    return -1.0;
}

}  // anonymous namespace

void setSite(double lat, double lon, double altM) {
    s_lat = lat; s_lon = lon; s_altM = altM;
    s_sat.site(lat, lon, altM);
}
void setMinElevation(float deg) { s_minEl = deg; }
int      trainSize()  { return s_count; }
double   trainAltKm() { return s_altKm; }
float    trainInc()   { return s_inc; }
uint32_t fetchedAt()  { return s_fetchedAt; }
uint32_t lastAttempt(){ return s_lastAttempt; }
const char* leadName(){ return (s_lead >= 0 && s_lead < s_count) ? s_cat[s_lead].name : ""; }

// Wipe the cached train (used when a fetch confirms there is no fresh train, so
// a later boot's load() doesn't resurrect a stale one).
static void clearCache() {
    LittleFS.remove(STARLINK_FILE);
    LittleFS.remove("/sl_time.txt");
}

int load() {
    s_count = 0; s_lead = -1;
    File f = LittleFS.open(STARLINK_FILE, "r");
    if (!f) return 0;
    while (f.available() && s_count < MAX_TRAIN) {
        String name = f.readStringUntil('\n');
        String l1   = f.readStringUntil('\n');
        String l2   = f.readStringUntil('\n');
        name.trim(); l1.trim(); l2.trim();
        if (l1.length() < 60 || l2.length() < 63) continue;
        if (l1[0] != '1' || l2[0] != '2') continue;
        addEntry(name, l1, l2);
    }
    f.close();
    summarize();
    File tf = LittleFS.open("/sl_time.txt", "r");      // recover the fetch time (staleness)
    if (tf) { s_fetchedAt = (uint32_t)tf.readStringUntil('\n').toInt(); tf.close(); }
    return s_count;
}

int fetch() {
    if (!Net::isConnected()) return -1;
    s_lastAttempt = (uint32_t)Net::nowUtc();   // record the attempt (throttles retries on failure)
    String url = "https://celestrak.org/NORAD/elements/gp.php?GROUP=last-30-days&FORMAT=tle";
    WiFiClientSecure client; client.setInsecure();
    HTTPClient http; http.setTimeout(20000);
    if (!http.begin(client, url)) return -1;
    http.addHeader("User-Agent", "HeavenlyPointer/1.0");
    if (http.GET() != HTTP_CODE_OK) { http.end(); return -1; }

    File raw = LittleFS.open(STARLINK_RAW, "w");
    if (!raw) { http.end(); return -1; }

    // Pass 1 (streaming): keep fresh Starlinks -> RAW, and histogram them by RAAN
    // (count + altitude + circular-mean accumulators) to find the launch clusters.
    int    hN[NBIN]   = {0};
    double hAlt[NBIN] = {0}, hS[NBIN] = {0}, hC[NBIN] = {0};
    WiFiClient* stream = http.getStreamPtr();
    uint8_t buf[256];
    String line, ln[3]; int li = 0;
    uint32_t lastData = millis();
    bool done = false;
    while (!done) {
        int avail = stream->available();
        if (avail > 0) {
            int n = stream->read(buf, avail < (int)sizeof(buf) ? avail : (int)sizeof(buf));
            lastData = millis();
            for (int i = 0; i < n; i++) {
                char c = (char)buf[i];
                if (c == '\r') continue;
                if (c == '\n') {
                    line.trim();
                    if (line.length()) {
                        ln[li++] = line;
                        if (li == 3) {
                            const String& nm = ln[0]; const String& l1 = ln[1]; const String& l2 = ln[2];
                            if (l1.length() >= 60 && l2.length() >= 63 && l1[0] == '1' && l2[0] == '2'
                                && ciHas(nm.c_str(), "STARLINK")) {
                                double mm = l2.substring(52, 63).toFloat();
                                double alt = altFromMM(mm);
                                if (mm > 14.0 && alt >= MIN_ALT && alt <= FRESH_ALT) {
                                    double raan = l2.substring(17, 25).toFloat();
                                    raw.println(nm); raw.println(l1); raw.println(l2);
                                    int b = (int)(raan / (360.0 / NBIN));
                                    if (b < 0) b = 0; if (b >= NBIN) b = NBIN - 1;
                                    double rr = raan * DEG2RAD;
                                    hN[b]++; hAlt[b] += alt; hS[b] += sin(rr); hC[b] += cos(rr);
                                }
                            }
                            li = 0;
                        }
                    }
                    line = "";
                } else line += c;
            }
        } else {
            if (!stream->connected()) done = true;
            else if (millis() - lastData > 8000) done = true;
            else delay(2);
        }
    }
    raw.close();
    http.end();

    // Pick the train's orbital plane. Bins are hard 10deg slices, so a launch can
    // straddle a boundary - MERGE each bin with neighbours whose circular-mean RAAN
    // is within RAAN_TOL (one plane) before judging it. Prefer the freshest (lowest
    // mean altitude) merged cluster with >= MIN_TRAIN members; else the largest
    // merged cluster if it clears MIN_FALLBACK; else honestly report no train.
    bool   found = false; double bestAlt = 1e9, targetRaan = 0;
    int    fbN = 0; double fbRaan = 0;
    for (int b = 0; b < NBIN; b++) {
        if (hN[b] == 0) continue;
        double rb = atan2(hS[b], hC[b]) * RAD2DEG; if (rb < 0) rb += 360;
        int mN = 0; double mAlt = 0, mS = 0, mC = 0;
        for (int k = 0; k < NBIN; k++) {
            if (hN[k] == 0) continue;
            double rk = atan2(hS[k], hC[k]) * RAD2DEG; if (rk < 0) rk += 360;
            if (circDist(rb, rk) <= RAAN_TOL) { mN += hN[k]; mAlt += hAlt[k]; mS += hS[k]; mC += hC[k]; }
        }
        double meanAlt = mAlt / mN;
        double mRaan   = atan2(mS, mC) * RAD2DEG; if (mRaan < 0) mRaan += 360;
        if (mN >= MIN_TRAIN && meanAlt < bestAlt) { bestAlt = meanAlt; targetRaan = mRaan; found = true; }
        if (mN > fbN) { fbN = mN; fbRaan = mRaan; }
    }
    if (!found) {
        if (fbN >= MIN_FALLBACK) targetRaan = fbRaan;
        else { LittleFS.remove(STARLINK_RAW); clearCache(); s_count = 0; s_lead = -1; return 0; }
    }

    // Pass 2: collect that cluster (RAAN within tolerance) into the train + cache.
    s_count = 0; s_lead = -1;
    File rd  = LittleFS.open(STARLINK_RAW, "r");
    File out = LittleFS.open(STARLINK_FILE, "w");
    while (rd && rd.available() && s_count < MAX_TRAIN) {
        String name = rd.readStringUntil('\n');
        String l1   = rd.readStringUntil('\n');
        String l2   = rd.readStringUntil('\n');
        name.trim(); l1.trim(); l2.trim();
        if (l1.length() < 60 || l2.length() < 63) continue;
        double raan = l2.substring(17, 25).toFloat();
        if (circDist(raan, targetRaan) > RAAN_TOL) continue;
        addEntry(name, l1, l2);
        if (out) { out.println(name); out.println(l1); out.println(l2); }
    }
    if (rd)  rd.close();
    if (out) out.close();
    LittleFS.remove(STARLINK_RAW);
    if (s_count == 0) { clearCache(); s_lead = -1; return 0; }   // nothing collected -> no stale cache
    summarize();
    s_fetchedAt = (uint32_t)Net::nowUtc();
    File tf = LittleFS.open("/sl_time.txt", "w");
    if (tf) { tf.println(s_fetchedAt); tf.close(); }
    return s_count;
}

Target update(time_t now) {
    Target best; double bestEl = -1000.0; int bestIdx = -1;
    for (int i = 0; i < s_count; i++) {
        Target t = computeTarget(i, now);
        if (!t.valid) continue;
        if (!ServoHead::reachable(t.az, t.el)) continue;
        if (t.el > bestEl) { bestEl = t.el; best = t; bestIdx = i; }
    }
    s_lead = bestIdx;
    if (best.valid) {
        strncpy(best.name, "Starlink train", sizeof(best.name) - 1);
        best.name[sizeof(best.name) - 1] = 0;
    }
    return best;
}

Sky::NextPass nextPass(time_t now) {
    Sky::NextPass best;
    const double jdNow = (double)now / 86400.0 + 2440587.5;
    double bestReachJd = 1e18, bestAnyJd = 1e18;
    char anyName[28] = {0};
    for (int i = 0; i < s_count; i++) {
        TleEntry& e = s_cat[i];
        s_sat.init(e.name, e.l1, e.l2);
        s_sat.initpredpoint((unsigned long)now, s_minEl);
        passinfo pass;
        if (!s_sat.nextpass(&pass, 20)) continue;
        if (pass.jdstart < bestAnyJd) { bestAnyJd = pass.jdstart; strncpy(anyName, "Starlink train", sizeof(anyName) - 1); }
        double jdReach = firstReachableJd(pass.jdstart, pass.jdstop, jdNow);
        if (jdReach < 0) continue;
        if (jdReach < bestReachJd) {
            bestReachJd = jdReach;
            best.valid = true; best.inReach = true;
            strncpy(best.name, "Starlink train", sizeof(best.name) - 1); best.name[sizeof(best.name) - 1] = 0;
            best.maxEl   = pass.maxelevation;
            best.aosUnix = (time_t)((jdReach - 2440587.5) * 86400.0);
        }
    }
    if (!best.valid && bestAnyJd < 1e17) {
        best.inReach = false;
        strncpy(best.name, anyName, sizeof(best.name) - 1); best.name[sizeof(best.name) - 1] = 0;
    }
    best.anyMatch = (s_count > 0);
    return best;
}

}  // namespace Starlink
