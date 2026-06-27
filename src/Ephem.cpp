// ============================================================================
//  Ephem.cpp  -  see Ephem.h. Schlyter's algorithm (paulschlyter.org).
// ============================================================================
#include "Ephem.h"
#include <math.h>

namespace Ephem {

static const double DEG  = M_PI / 180.0;
static const double R2D  = 180.0 / M_PI;
static const double AU_KM = 149597870.7;     // 1 astronomical unit, km
static const double ER_KM = 6371.0;          // 1 Earth radius (mean), km

// ---- degree-based trig helpers --------------------------------------------
static double rev(double x)     { x = fmod(x, 360.0); return x < 0 ? x + 360.0 : x; }
static double sind(double x)     { return sin(x * DEG); }
static double cosd(double x)     { return cos(x * DEG); }
static double tand(double x)     { return tan(x * DEG); }
static double asind(double x)    { return asin(x) * R2D; }
static double atan2d(double y, double x) { return atan2(y, x) * R2D; }
static double acosd(double x)    { if (x > 1) x = 1; if (x < -1) x = -1; return acos(x) * R2D; }

// Schlyter day number: epoch 2000 Jan 0.0 TDT = JD 2451543.5. Includes the UT
// fraction.  JD = utc/86400 + 2440587.5  ->  d = JD - 2451543.5.
static double dayNum(time_t utc) { return (double)utc / 86400.0 - 10956.0; }
static double utHours(time_t utc) { long s = (long)(utc % 86400L); if (s < 0) s += 86400; return s / 3600.0; }

// Eccentric anomaly (degrees) from mean anomaly M and eccentricity e (Kepler).
static double eccAnom(double M, double e) {
    double E = M + R2D * e * sind(M) * (1.0 + e * cosd(M));
    for (int k = 0; k < 3; k++) {                // a few Newton steps (enough even for the Moon)
        double dE = (E - R2D * e * sind(E) - M) / (1.0 - e * cosd(E));
        E -= dE;
        if (fabs(dE) < 1e-6) break;
    }
    return E;
}

// ---- the Sun: geocentric. Also yields Ls (mean longitude, for sidereal time),
//      Msun (mean anomaly, for the Moon's perturbations) and the geocentric
//      ecliptic rectangle xs,ys (AU, for the planets' geocentric conversion). --
static void sun(double d, double& raDeg, double& decDeg, double& distAU,
                double& Ls, double& Msun, double& xs, double& ys, double& eclLon) {
    double w   = 282.9404 + 4.70935e-5 * d;
    double e   = 0.016709 - 1.151e-9 * d;
    double M   = rev(356.0470 + 0.9856002585 * d);
    double ecl = 23.4393 - 3.563e-7 * d;
    double E   = eccAnom(M, e);
    double xv  = cosd(E) - e;
    double yv  = sqrt(1.0 - e * e) * sind(E);
    double v   = atan2d(yv, xv);
    double r   = sqrt(xv * xv + yv * yv);
    double lon = rev(v + w);
    eclLon = lon;
    Msun = M; Ls = rev(M + w);
    xs = r * cosd(lon); ys = r * sind(lon);
    double xe = xs, ye = ys * cosd(ecl), ze = ys * sind(ecl);
    raDeg = rev(atan2d(ye, xe));
    decDeg = atan2d(ze, sqrt(xe * xe + ye * ye));
    distAU = r;
}

// ---- planet orbital elements (linear in day number d) ----------------------
struct Elem { double N, i, w, a, e, M; };
static Elem planetElem(uint8_t body, double d) {
    switch (body) {
        case MERCURY: return { rev(48.3313 + 3.24587e-5 * d), 7.0047 + 5.00e-8 * d, 29.1241 + 1.01444e-5 * d, 0.387098, 0.205635 + 5.59e-10 * d, rev(168.6562 + 4.0923344368 * d) };
        case VENUS:   return { rev(76.6799 + 2.46590e-5 * d), 3.3946 + 2.75e-8 * d, 54.8910 + 1.38374e-5 * d, 0.723330, 0.006773 - 1.302e-9 * d, rev(48.0052 + 1.6021302244 * d) };
        case MARS:    return { rev(49.5574 + 2.11081e-5 * d), 1.8497 - 1.78e-8 * d, 286.5016 + 2.92961e-5 * d, 1.523688, 0.093405 + 2.516e-9 * d, rev(18.6021 + 0.5240207766 * d) };
        case JUPITER: return { rev(100.4542 + 2.76854e-5 * d), 1.3030 - 1.557e-7 * d, 273.8777 + 1.64505e-5 * d, 5.20256, 0.048498 + 4.469e-9 * d, rev(19.8950 + 0.0830853001 * d) };
        case SATURN:  return { rev(113.6634 + 2.38980e-5 * d), 2.4886 - 1.081e-7 * d, 339.3939 + 2.97661e-5 * d, 9.55475, 0.055546 - 9.499e-9 * d, rev(316.9670 + 0.0334442282 * d) };
        case URANUS:  return { rev(74.0005 + 1.3978e-5 * d), 0.7733 + 1.9e-8 * d, 96.6612 + 3.0565e-5 * d, 19.18171 - 1.55e-8 * d, 0.047318 + 7.45e-9 * d, rev(142.5905 + 0.011725806 * d) };
        default:      return { rev(131.7806 + 3.0173e-5 * d), 1.7700 - 2.55e-7 * d, 272.8461 - 6.027e-6 * d, 30.05826 + 3.313e-8 * d, 0.008606 + 2.15e-9 * d, rev(260.2471 + 0.005995147 * d) }; // NEPTUNE
    }
}

static void planet(uint8_t body, double d, double xs, double ys,
                   double& raDeg, double& decDeg, double& distAU) {
    Elem o = planetElem(body, d);
    double ecl = 23.4393 - 3.563e-7 * d;
    double E = eccAnom(o.M, o.e);
    double xv = o.a * (cosd(E) - o.e);
    double yv = o.a * sqrt(1.0 - o.e * o.e) * sind(E);
    double v = rev(atan2d(yv, xv));
    double r = sqrt(xv * xv + yv * yv);
    double xh = r * (cosd(o.N) * cosd(v + o.w) - sind(o.N) * sind(v + o.w) * cosd(o.i));
    double yh = r * (sind(o.N) * cosd(v + o.w) + cosd(o.N) * sind(v + o.w) * cosd(o.i));
    double zh = r * (sind(v + o.w) * sind(o.i));
    double xg = xh + xs, yg = yh + ys, zg = zh;           // heliocentric -> geocentric ecliptic
    double xe = xg;
    double ye = yg * cosd(ecl) - zg * sind(ecl);
    double ze = yg * sind(ecl) + zg * cosd(ecl);
    raDeg = rev(atan2d(ye, xe));
    decDeg = atan2d(ze, sqrt(xe * xe + ye * ye));
    distAU = sqrt(xg * xg + yg * yg + zg * zg);
}

// ---- the Moon: geocentric, with the main perturbations -> ~few-arcmin. ------
//      Returns geocentric RA/Dec (deg), distance (Earth radii), and the horizon
//      parallax (deg) used for the topocentric correction in raDecToAzEl().
static void moon(double d, double Ls, double Msun,
                 double& raDeg, double& decDeg, double& distER, double& parallaxDeg, double& eclLon) {
    double N = rev(125.1228 - 0.0529538083 * d);
    double i = 5.1454;
    double w = rev(318.0634 + 0.1643573223 * d);
    double a = 60.2666;
    double e = 0.054900;
    double M = rev(115.3654 + 13.0649929509 * d);
    double ecl = 23.4393 - 3.563e-7 * d;
    double E = eccAnom(M, e);
    double xv = a * (cosd(E) - e);
    double yv = a * sqrt(1.0 - e * e) * sind(E);
    double v = rev(atan2d(yv, xv));
    double r = sqrt(xv * xv + yv * yv);
    double xh = r * (cosd(N) * cosd(v + w) - sind(N) * sind(v + w) * cosd(i));
    double yh = r * (sind(N) * cosd(v + w) + cosd(N) * sind(v + w) * cosd(i));
    double zh = r * (sind(v + w) * sind(i));
    double lon = rev(atan2d(yh, xh));
    double lat = atan2d(zh, sqrt(xh * xh + yh * yh));
    // perturbations (degrees)
    double Lm = rev(N + w + M);          // Moon's mean longitude
    double D  = rev(Lm - Ls);            // mean elongation
    double F  = rev(Lm - N);             // argument of latitude
    double Mm = M, Ms = Msun;
    lon += -1.274 * sind(Mm - 2 * D) + 0.658 * sind(2 * D) - 0.186 * sind(Ms)
         - 0.059 * sind(2 * Mm - 2 * D) - 0.057 * sind(Mm - 2 * D + Ms) + 0.053 * sind(Mm + 2 * D)
         + 0.046 * sind(2 * D - Ms) + 0.041 * sind(Mm - Ms) - 0.035 * sind(D)
         - 0.031 * sind(Mm + Ms) - 0.015 * sind(2 * F - 2 * D) + 0.011 * sind(Mm - 4 * D);
    lat += -0.173 * sind(F - 2 * D) - 0.055 * sind(Mm - F - 2 * D) - 0.046 * sind(Mm + F - 2 * D)
         + 0.033 * sind(F + 2 * D) + 0.017 * sind(2 * Mm + F);
    r += -0.58 * cosd(Mm - 2 * D) - 0.46 * cosd(2 * D);
    eclLon = rev(lon);
    // ecliptic -> equatorial
    double xec = r * cosd(lat) * cosd(lon);
    double yec = r * cosd(lat) * sind(lon);
    double zec = r * sind(lat);
    double xe = xec;
    double ye = yec * cosd(ecl) - zec * sind(ecl);
    double ze = yec * sind(ecl) + zec * cosd(ecl);
    raDeg = rev(atan2d(ye, xe));
    decDeg = atan2d(ze, sqrt(xe * xe + ye * ye));
    distER = r;
    parallaxDeg = asind(1.0 / r);        // ~0.95 deg
}

// ---- sidereal time + horizon transform (with optional Moon parallax) -------
//      Ls (Sun mean longitude) sets GMST0; valid for any object that tick.
static void horizon(double raDeg, double decDeg, double Ls, double uth,
                    double latDeg, double lonDeg, double parallaxDeg,
                    double& azDeg, double& elDeg) {
    double GMST0 = rev(Ls + 180.0);
    double LST   = rev(GMST0 + uth * 15.0 + lonDeg);
    double HA    = rev(LST - raDeg);
    if (parallaxDeg > 0.0) {                              // topocentric shift (Moon)
        double gclat = latDeg - 0.1924 * sind(2 * latDeg);
        double rho   = 0.99833 + 0.00167 * cosd(2 * latDeg);
        double g     = atan2d(tand(gclat), cosd(HA));
        double topRA  = raDeg  - parallaxDeg * rho * cosd(gclat) * sind(HA) / cosd(decDeg);
        // sind(g)==0 exactly at the equator (gclat==0); the dec shift -> 0/0 there.
        // Guard it (the latitudinal parallax term is ~0 at the equator anyway).
        double sg = sind(g);
        double topDec = (fabs(sg) > 1e-9)
                      ? decDeg - parallaxDeg * rho * sind(gclat) * sind(g - decDeg) / sg
                      : decDeg;
        raDeg = topRA; decDeg = topDec;
        HA = rev(LST - raDeg);
    }
    double x = cosd(HA) * cosd(decDeg);
    double y = sind(HA) * cosd(decDeg);
    double z = sind(decDeg);
    double xhor = x * sind(latDeg) - z * cosd(latDeg);
    double yhor = y;
    double zhor = x * cosd(latDeg) + z * sind(latDeg);
    azDeg = rev(atan2d(yhor, xhor) + 180.0);             // 0=N, 90=E
    elDeg = asind(zhor);
}

// ===========================================================================
//  Public API
// ===========================================================================
static const char* kBodyNames[BODY_COUNT] = {
    "Sun", "Moon", "Mercury", "Venus", "Mars", "Jupiter", "Saturn", "Uranus", "Neptune"
};
const char* bodyName(uint8_t b) { return b < BODY_COUNT ? kBodyNames[b] : "?"; }

void bodyAzEl(uint8_t body, time_t utc, double latDeg, double lonDeg,
              double& azDeg, double& elDeg, double& distKm) {
    double d = dayNum(utc), uth = utHours(utc);
    double sRa, sDec, sAU, Ls, Msun, xs, ys, sLon;
    sun(d, sRa, sDec, sAU, Ls, Msun, xs, ys, sLon);

    double ra, dec, par = 0.0;
    if (body == SUN) {
        ra = sRa; dec = sDec; distKm = sAU * AU_KM;
    } else if (body == MOON) {
        double er, mLon; moon(d, Ls, Msun, ra, dec, er, par, mLon); distKm = er * ER_KM;
    } else {
        double au; planet(body, d, xs, ys, ra, dec, au); distKm = au * AU_KM;
    }
    horizon(ra, dec, Ls, uth, latDeg, lonDeg, par, azDeg, elDeg);
}

// ---- fixed catalog: bright stars + deep-sky objects (J2000) ----------------
struct Fixed { const char* name; float raDeg; float decDeg; float distLy; };  // distance in light-years
static const Fixed kFixed[] = {
    // Bright stars (distance, light-years)
    { "Sirius",      101.287f, -16.716f,        8.6f }, { "Canopus",      95.988f, -52.696f,      310.0f },
    { "Arcturus",    213.915f,  19.182f,       36.7f }, { "Vega",        279.234f,  38.784f,       25.0f },
    { "Capella",      79.172f,  45.998f,       42.9f }, { "Rigel",        78.634f,  -8.202f,      860.0f },
    { "Procyon",     114.825f,   5.225f,       11.5f }, { "Betelgeuse",   88.793f,   7.407f,      550.0f },
    { "Altair",      297.696f,   8.868f,       16.7f }, { "Aldebaran",    68.980f,  16.509f,       65.0f },
    { "Antares",     247.352f, -26.432f,      550.0f }, { "Spica",       201.298f, -11.161f,      250.0f },
    { "Pollux",      116.329f,  28.026f,       33.8f }, { "Fomalhaut",   344.413f, -29.622f,       25.1f },
    { "Deneb",       310.358f,  45.280f,     2600.0f }, { "Regulus",     152.093f,  11.967f,       79.0f },
    { "Castor",      113.650f,  31.888f,       51.0f }, { "Polaris",      37.954f,  89.264f,      433.0f },
    { "Bellatrix",    81.283f,   6.350f,      250.0f }, { "Mizar",       200.981f,  54.925f,       83.0f },
    // Deep-sky (Messier)
    { "M31 Andromeda", 10.685f,  41.269f, 2537000.0f }, { "M42 Orion Neb", 83.822f,  -5.391f,     1344.0f },
    { "M45 Pleiades",  56.750f,  24.117f,     444.0f }, { "M44 Beehive",  130.100f,  19.667f,      577.0f },
    { "M13 Hercules", 250.423f,  36.460f,   22200.0f }, { "M57 Ring Neb", 283.396f,  33.029f,     2300.0f },
    { "M27 Dumbbell", 299.901f,  22.721f,    1360.0f }, { "M81 Bode",     148.888f,  69.065f, 11800000.0f },
    { "M51 Whirlpool",202.470f,  47.195f,23000000.0f }, { "M8 Lagoon",    270.900f, -24.383f,     4100.0f },
    { "M104 Sombrero",189.998f, -11.623f,29300000.0f }, { "M7 Ptolemy",   268.450f, -34.793f,      980.0f },
};
static const int kFixedCount = sizeof(kFixed) / sizeof(kFixed[0]);

int         starCount()       { return kFixedCount; }
const char* starName(int i)   { return (i >= 0 && i < kFixedCount) ? kFixed[i].name : "?"; }
float       starDistanceLy(int i) { return (i >= 0 && i < kFixedCount) ? kFixed[i].distLy : 0.0f; }

void raDecToAzEl(double raDeg, double decDeg, time_t utc, double latDeg, double lonDeg,
                 double& azDeg, double& elDeg) {
    double d = dayNum(utc), uth = utHours(utc);
    double sRa, sDec, sAU, Ls, Msun, xs, ys, sLon;
    sun(d, sRa, sDec, sAU, Ls, Msun, xs, ys, sLon);
    horizon(raDeg, decDeg, Ls, uth, latDeg, lonDeg, 0.0, azDeg, elDeg);
}

void starAzEl(int i, time_t utc, double latDeg, double lonDeg, double& azDeg, double& elDeg) {
    if (i < 0 || i >= kFixedCount) { azDeg = 0; elDeg = -90; return; }
    raDecToAzEl(kFixed[i].raDeg, kFixed[i].decDeg, utc, latDeg, lonDeg, azDeg, elDeg);
}

// ---- comet catalog: orbital elements (MPC, snapshot 2026-06) ----------------
//  T = perihelion time as a Schlyter day number; q AU; e; i/w/N degrees. Periodic
//  comets have stable elements; positions are solved fresh from the orbit each tick.
struct Comet { const char* name; double T; double q; double e; double i; double w; double N; };
static const Comet kComets[] = {
    { "1P/Halley",            22498.0397, 0.571138, 0.968019, 162.1810, 112.2429,  59.3431 },
    { "2P/Encke",              9903.2289, 0.338653, 0.847302,  11.3480, 187.2848, 334.0195 },
    { "8P/Tuttle",             7912.2686, 1.022924, 0.820751,  54.9788, 207.4792, 270.1876 },
    { "12P/Pons-Brooks",       8878.1956, 0.781752, 0.954742,  74.1601, 199.0310, 255.8650 },
    { "19P/Borrelly",         10573.5849, 1.308216, 0.637500,  29.3048, 352.0187,  74.2149 },
    { "21P/Giacobini-Zinner",  9216.3510, 1.008086, 0.711142,  32.0676, 172.9367, 195.2791 },
    { "67P/Churyumov-Gers.",  10327.5052, 1.212199, 0.649543,   3.8664,  22.2373,  36.2911 },
    { "81P/Wild 2",           10727.7017, 1.593844, 0.538089,   3.2390,  41.5506, 136.1099 },
    { "103P/Hartley 2",        8686.1284, 1.066847, 0.693127,  13.6003, 181.3349, 219.7643 },
    { "Hale-Bopp",            -1006.9654, 0.922909, 0.994903,  89.7506, 130.7052, 281.7752 },
    // Interstellar visitors (hyperbolic, e > 1):
    { "1I/'Oumuamua",          6462.4886, 0.255240, 1.199252, 122.6778, 241.6845,  24.5997 },
    { "2I/Borisov",            7283.0572, 1.997724, 3.345952,  44.2624, 209.2911, 307.8024 },
    { "3I/ATLAS",              9434.4825, 1.356507, 6.139884, 175.1129, 128.0055, 322.1535 },
};
static const int kCometCount = sizeof(kComets) / sizeof(kComets[0]);

int         cometCount()     { return kCometCount; }
const char* cometName(int i) { return (i >= 0 && i < kCometCount) ? kComets[i].name : "?"; }

// Robust eccentric anomaly (degrees) for high-e comet orbits.
static double cometEccAnom(double Mdeg, double e) {
    double M = rev(Mdeg) * DEG;                  // radians, [0,2pi)
    double E = (e < 0.8) ? M : M_PI;             // good start for near-parabolic
    for (int k = 0; k < 80; k++) {
        double dE = (E - e * sin(E) - M) / (1.0 - e * cos(E));
        E -= dE;
        if (fabs(dE) < 1e-11) break;
    }
    return E * R2D;
}

void cometAzEl(int i, time_t utc, double latDeg, double lonDeg,
               double& azDeg, double& elDeg, double& distKm) {
    if (i < 0 || i >= kCometCount) { azDeg = 0; elDeg = -90; distKm = 0; return; }
    const Comet& c = kComets[i];
    double d = dayNum(utc), uth = utHours(utc);
    double sRa, sDec, sAU, Ls, Msun, xs, ys, sLon;
    sun(d, sRa, sDec, sAU, Ls, Msun, xs, ys, sLon);   // xs,ys = Sun's geocentric ecliptic (AU)
    double ecl = 23.4393 - 3.563e-7 * d;
    double dt = d - c.T;                              // days since perihelion
    double v, r;
    if (c.e < 1.0) {                                  // elliptical: Kepler
        double a = c.q / (1.0 - c.e);
        double M = 0.9856076686 * dt / pow(a, 1.5);   // mean anomaly (deg)
        double E = cometEccAnom(M, c.e);
        double xv = a * (cosd(E) - c.e);
        double yv = a * sqrt(1.0 - c.e * c.e) * sind(E);
        v = atan2d(yv, xv); r = sqrt(xv * xv + yv * yv);
    } else if (c.e > 1.0) {                           // hyperbolic: hyperbolic Kepler
        double a = c.q / (c.e - 1.0);
        double Mh = 0.01720209895 * dt / pow(a, 1.5); // hyperbolic mean anomaly (rad)
        double F = asinh(Mh / c.e);                   // good initial guess
        for (int k = 0; k < 80; k++) {
            double dF = (c.e * sinh(F) - F - Mh) / (c.e * cosh(F) - 1.0);
            F -= dF;
            if (fabs(dF) < 1e-12) break;
        }
        v = 2.0 * atan(sqrt((c.e + 1.0) / (c.e - 1.0)) * tanh(F / 2.0)) * R2D;
        r = a * (c.e * cosh(F) - 1.0);
    } else {                                          // parabolic (e == 1): Barker
        double W = 0.0364911624 * dt / (c.q * sqrt(c.q));
        double G = W / 2.0;
        double Y = cbrt(fabs(G) + sqrt(G * G + 1.0)); // |G| form avoids cancellation for G<0
        double s = Y - 1.0 / Y;                       // tan(v/2)
        if (G < 0.0) s = -s;
        v = 2.0 * atan(s) * R2D; r = c.q * (1.0 + s * s);
    }
    double xh = r * (cosd(c.N) * cosd(v + c.w) - sind(c.N) * sind(v + c.w) * cosd(c.i));
    double yh = r * (sind(c.N) * cosd(v + c.w) + cosd(c.N) * sind(v + c.w) * cosd(c.i));
    double zh = r * (sind(v + c.w) * sind(c.i));
    double xg = xh + xs, yg = yh + ys, zg = zh;       // heliocentric -> geocentric ecliptic
    double xe = xg;
    double ye = yg * cosd(ecl) - zg * sind(ecl);
    double ze = yg * sind(ecl) + zg * cosd(ecl);
    double ra  = rev(atan2d(ye, xe));
    double dec = atan2d(ze, sqrt(xe * xe + ye * ye));
    distKm = sqrt(xg * xg + yg * yg + zg * zg) * AU_KM;
    horizon(ra, dec, Ls, uth, latDeg, lonDeg, 0.0, azDeg, elDeg);
}

// ---- Sun & Moon time-bound data --------------------------------------------
static const char* phaseName(double age) {
    if (age < 22.5 || age >= 337.5) return "New Moon";
    if (age < 67.5)  return "Waxing Crescent";
    if (age < 112.5) return "First Quarter";
    if (age < 157.5) return "Waxing Gibbous";
    if (age < 202.5) return "Full Moon";
    if (age < 247.5) return "Waning Gibbous";
    if (age < 292.5) return "Last Quarter";
    return "Waning Crescent";
}

MoonPhase moonPhase(time_t utc) {
    double d = dayNum(utc);
    double ra, dec, au, Ls, Msun, xs, ys, sLon;
    sun(d, ra, dec, au, Ls, Msun, xs, ys, sLon);
    double mra, mdec, mer, par, mLon;
    moon(d, Ls, Msun, mra, mdec, mer, par, mLon);
    double age = rev(mLon - sLon);                       // elongation: 0=new, 180=full
    MoonPhase p;
    p.age    = age;
    p.illum  = (1.0 - cosd(age)) / 2.0;
    p.waxing = (age < 180.0);
    p.name   = phaseName(age);
    return p;
}

bool sunTimes(time_t utc, double latDeg, double lonDeg,
              time_t& riseUtc, time_t& setUtc, time_t& noonUtc) {
    time_t day0 = (utc / 86400) * 86400;                 // 0h UT of the day containing utc
    double d = dayNum(day0) + 0.5;                       // ~noon UT for the Sun's elements
    double ra, dec, au, Ls, Msun, xs, ys, sLon;
    sun(d, ra, dec, au, Ls, Msun, xs, ys, sLon);
    double GMST0 = rev(Ls + 180.0);
    double transitUT = rev(ra - GMST0 - lonDeg) / 15.0;  // UT hours [0,24) when HA=0 (solar noon)
    noonUtc = day0 + (time_t)(transitUT * 3600.0 + 0.5);
    // -0.833 deg accounts for refraction + the Sun's apparent radius at the horizon.
    double cosH0 = (sind(-0.833) - sind(latDeg) * sind(dec)) / (cosd(latDeg) * cosd(dec));
    if (cosH0 < -1.0 || cosH0 > 1.0) return false;       // polar day / night: no rise/set
    double H0 = acosd(cosH0) / 15.0;                     // half the day length, hours
    riseUtc = day0 + (time_t)((transitUT - H0) * 3600.0 + 0.5);
    setUtc  = day0 + (time_t)((transitUT + H0) * 3600.0 + 0.5);
    return true;
}

// Moonrise / moonset for the day containing utc. The Moon moves too fast for the
// Sun's static-element method, so we scan its topocentric altitude (parallax is
// already applied by bodyAzEl) for the -0.833 deg horizon crossings and refine by
// linear interpolation. 0 = that event doesn't happen on this UTC day.
bool moonTimes(time_t utc, double latDeg, double lonDeg, time_t& riseUtc, time_t& setUtc) {
    time_t day0 = (utc / 86400) * 86400;
    const double H0 = -0.833;
    riseUtc = 0; setUtc = 0;
    double prevEl = 0; time_t prevT = 0;
    for (int m = 0; m <= 1440; m += 5) {
        time_t t = day0 + (time_t)m * 60;
        double az, el, dk; bodyAzEl(MOON, t, latDeg, lonDeg, az, el, dk);
        if (m > 0) {
            double f = (H0 - prevEl) / (el - prevEl);                 // crossing fraction
            if (prevEl < H0 && el >= H0 && riseUtc == 0) riseUtc = prevT + (time_t)(f * (t - prevT) + 0.5);
            if (prevEl >= H0 && el < H0 && setUtc == 0)  setUtc  = prevT + (time_t)(f * (t - prevT) + 0.5);
        }
        prevEl = el; prevT = t;
    }
    return riseUtc != 0 || setUtc != 0;
}

}  // namespace Ephem
