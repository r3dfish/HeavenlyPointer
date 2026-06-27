// ============================================================================
//  Balloon.cpp  -  see Balloon.h
// ============================================================================
#include "Balloon.h"
#include "config.h"
#include "ServoHead.h"
#include <WiFi.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

namespace Balloon {
namespace {

constexpr int    MAX_BALLOONS = 24;
constexpr double R_EARTH      = 6371.0;            // km
constexpr double FT2KM        = 0.0003048;
constexpr double KT2KMS       = 0.514444 / 1000.0; // knots -> km/s
constexpr double DEG          = M_PI / 180.0, R2D = 180.0 / M_PI;
constexpr double MIN_ALOFT_KM = 1.0;               // below this it's a ground station
constexpr uint32_t STALE_MS   = 30UL * 60UL * 1000UL;   // forget a balloon unheard this long
constexpr uint32_t RECONNECT_MS = 15000UL;         // retry the APRS-IS link this often
const char*      APRS_HOST    = "rotate.aprs2.net";
constexpr uint16_t APRS_PORT  = 14580;

struct Bln {
    char     name[10];
    double   lat, lon, altKm;
    double   gsKms, track;        // ground speed (km/s) + course, from APRS CSE/SPD
    double   az, el, slantKm;     // look-angle at last beacon
    uint32_t heardMs;
};
Bln      g_b[MAX_BALLOONS];
int      g_count = 0;
char     s_selName[10] = "";
int      s_selIdx = 0;
bool     s_manual  = false;

double   s_lat = 0, s_lon = 0, s_altKm = 0;
int      s_rangeKm = BALLOON_RANGE_KM;
bool     s_started = false;
uint32_t s_lastTry = 0;
uint32_t s_lastData = 0;      // last time bytes arrived (dead-link watchdog)
WiFiClient s_cli;
String   s_line;

double sind(double x){ return sin(x*DEG); }
double cosd(double x){ return cos(x*DEG); }
double rev(double x){ x = fmod(x,360.0); return x<0 ? x+360.0 : x; }

// Topocentric look-angle observer -> (lat,lon,altKm) via ECEF->ENU (spherical).
void lookAngle(double latA,double lonA,double altAKm,double& az,double& el,double& slant){
    double clo=cosd(s_lon),slo=sind(s_lon),cla=cosd(s_lat),sla=sind(s_lat);
    double ro=R_EARTH+s_altKm, ra=R_EARTH+altAKm;
    double xo=ro*cla*clo, yo=ro*cla*slo, zo=ro*sla;
    double claA=cosd(latA),slaA=sind(latA),cloA=cosd(lonA),sloA=sind(lonA);
    double xa=ra*claA*cloA, ya=ra*claA*sloA, za=ra*slaA;
    double dx=xa-xo, dy=ya-yo, dz=za-zo;
    double E=-slo*dx+clo*dy;
    double N=-sla*clo*dx-sla*slo*dy+cla*dz;
    double U= cla*clo*dx+cla*slo*dy+sla*dz;
    az=rev(atan2(E,N)*R2D);
    el=atan2(U,sqrt(E*E+N*N))*R2D;
    slant=sqrt(dx*dx+dy*dy+dz*dz);
}

void dropStale(uint32_t nowMs){
    for(int i=0;i<g_count;){
        if(nowMs-g_b[i].heardMs > STALE_MS){
            g_b[i]=g_b[--g_count];                 // swap-remove
        } else i++;
    }
}

// Insert/update a balloon by name; recompute its look-angle.
void upsert(const char* name,double lat,double lon,double altKm,double gsKms,double track,uint32_t nowMs){
    int idx=-1;
    for(int i=0;i<g_count;i++) if(!strcmp(g_b[i].name,name)){ idx=i; break; }
    if(idx<0){
        if(g_count<MAX_BALLOONS) idx=g_count++;
        else {                                     // full: evict the oldest
            idx=0; for(int i=1;i<g_count;i++) if(g_b[i].heardMs<g_b[idx].heardMs) idx=i;
        }
        strncpy(g_b[idx].name,name,sizeof(g_b[idx].name)-1); g_b[idx].name[sizeof(g_b[idx].name)-1]=0;
    }
    Bln& b=g_b[idx];
    b.lat=lat; b.lon=lon; b.altKm=altKm; b.gsKms=gsKms; b.track=track; b.heardMs=nowMs;
    lookAngle(lat,lon,altKm,b.az,b.el,b.slantKm);
}

// ---- APRS parsing -------------------------------------------------------
// Uncompressed "DDMM.hhN<tbl>DDDMM.hhW<sym>CSE/SPD.../A=NNNNNN". Returns true +
// fills out-params if it's a balloon (symbol 'O') that is aloft.
bool parsePosition(const char* body,double& lat,double& lon,char& sym,
                   double& altKm,double& gsKms,double& track){
    // DDMM.hh N  /  DDDMM.hh W  sym
    if(strlen(body)<19) return false;
    for(int i=0;i<7;i++) if(i!=4 && !isdigit((unsigned char)body[i])) return false;  // DDMM.hh
    if(body[4]!='.') return false;
    char ns=body[7]; if(ns!='N'&&ns!='S') return false;
    // body[8] = symbol table
    const char* lonp=body+9;
    for(int i=0;i<8;i++) if(i!=5 && !isdigit((unsigned char)lonp[i])) return false;  // DDDMM.hh
    if(lonp[5]!='.') return false;
    char ew=lonp[8]; if(ew!='E'&&ew!='W') return false;
    sym=lonp[9];
    // Minutes via fixed stack buffers (no per-packet String heap churn).
    char mb[6]; memcpy(mb, body + 2, 5); mb[5] = 0;
    double dla=(body[0]-'0')*10+(body[1]-'0');
    lat=dla+atof(mb)/60.0; if(ns=='S') lat=-lat;
    char nb[6]; memcpy(nb, lonp + 3, 5); nb[5] = 0;
    double dlo=(lonp[0]-'0')*100+(lonp[1]-'0')*10+(lonp[2]-'0');
    lon=dlo+atof(nb)/60.0; if(ew=='W') lon=-lon;
    // course/speed: "CCC/SSS" right after the symbol (optional)
    gsKms=0; track=0;
    const char* rest=lonp+10;
    if(strlen(rest)>=7 && isdigit((unsigned char)rest[0]) && rest[3]=='/'){
        char cb[4]; memcpy(cb, rest, 3);     cb[3]=0; track=atof(cb);
        char sb[4]; memcpy(sb, rest + 4, 3); sb[3]=0; gsKms=atof(sb)*KT2KMS;
    }
    const char* a=strstr(rest,"/A=");
    if(!a) return false;                           // need an altitude to be a real HAB
    altKm=atol(a+3)*FT2KM;
    return (sym=='O' && altKm>=MIN_ALOFT_KM);
}

// One APRS-IS line: SRC>DEST,path:INFO
void parseLine(const char* line,uint32_t nowMs){
    if(line[0]=='#'||!line[0]) return;             // server comment / keepalive
    const char* gt=strchr(line,'>');  if(!gt) return;
    const char* colon=strchr(line,':'); if(!colon||colon<gt) return;
    char name[10]={0};
    const char* inf=colon+1;
    char t=inf[0];
    const char* body=nullptr;
    if(t=='!'||t=='=') body=inf+1;
    else if(t=='/'||t=='@') body=(strlen(inf)>8)?inf+8:nullptr;     // skip 7-char timestamp
    else if(t==';'){                               // object: ;NAME_____*ts<pos>
        if(strlen(inf)<19) return;
        if(inf[10]!='*') return;                   // skip killed objects ('_' indicator)
        int n=0; for(int i=1;i<=9 && inf[i]!=' ' && inf[i]!='*';i++){ name[n++]=inf[i]; }
        name[n]=0;
        body=inf+18;                               // 1+9+1(*)+7(ts)
    } else return;
    if(!body) return;
    if(!name[0]){                                  // station packet: name = source call
        int n=0; for(const char* p=line; p<gt && n<9; ++p) name[n++]=*p; name[n]=0;
    }
    double lat,lon,altKm,gsKms,track; char sym;
    if(parsePosition(body,lat,lon,sym,altKm,gsKms,track))
        upsert(name,lat,lon,altKm,gsKms,track,nowMs);
}

void connect(){
    if(WiFi.status()!=WL_CONNECTED) return;
    s_cli.stop();
    if(!s_cli.connect(APRS_HOST,APRS_PORT,2500)) return;   // short: this blocks the loop
    // read-only login (passcode -1) with a range filter around the observer
    char buf[128];
    snprintf(buf,sizeof(buf),"user N0CALL pass -1 vers HeavenlyPointer %s filter r/%.4f/%.4f/%d\r\n",
             FW_VERSION, s_lat, s_lon, s_rangeKm);
    s_cli.print(buf);
    s_line="";
    s_lastData=millis();           // grace period before the dead-link watchdog
}

Target buildTarget(int i){
    Target t;
    if(i<0||i>=g_count) return t;
    Bln& b=g_b[i];
    strncpy(t.name,b.name,sizeof(t.name)-1); t.name[sizeof(t.name)-1]=0;
    t.az=b.az; t.el=b.el; t.rangeKm=b.slantKm; t.altKm=b.altKm; t.velKms=b.gsKms;
    t.kind=4;                                      // balloon
    t.valid=ServoHead::reachable((float)b.az,(float)b.el);
    return t;
}

}  // anonymous namespace

void setSite(double lat,double lon,double altM){
    // A no-op re-site (e.g. saving config with unchanged coords) shouldn't wipe an
    // active track - only act on a real move.
    if(fabs(lat-s_lat)<1e-3 && fabs(lon-s_lon)<1e-3){ s_altKm=altM/1000.0; return; }
    s_lat=lat; s_lon=lon; s_altKm=altM/1000.0;
    // Relocating changes which balloons are in range: drop the link (so it
    // reconnects with the new r/lat/lon filter) and the now-irrelevant list.
    g_count=0; s_selName[0]=0; s_cli.stop();
}
void setRange(int km){
    if(km<10)km=10; if(km>2000)km=2000;
    if(km!=s_rangeKm){ s_rangeKm=km; s_cli.stop(); }   // reconnect with the new filter
}
bool listening(){ return s_cli.connected(); }
bool started(){ return s_started; }
int  count(){ return g_count; }
int  currentIndex(){ return s_selIdx; }
const char* nameAt(int i){ return (i>=0&&i<g_count)?g_b[i].name:"?"; }

void begin(){ s_started=true; }     // service() owns the (throttled) connecting

void service(bool mayConnect){
    if(!s_started) return;
    // Off the balloon screen: drop the link + heard list so an idle TCP socket
    // doesn't linger (and we don't burn CPU parsing APRS traffic) all session.
    if(!mayConnect){ if(s_cli.connected()){ s_cli.stop(); g_count=0; s_selName[0]=0; } return; }
    uint32_t now=millis();
    if(!s_cli.connected()){
        // Only (re)connect while the user is on the balloon screen, so the blocking
        // TCP connect can never stall the loop on other categories; throttled either
        // way. Reads keep running below when connected (background accumulation).
        if(mayConnect && now-s_lastTry>=RECONNECT_MS){ connect(); s_lastTry=now; }
        return;
    }
    int guard=0;
    while(s_cli.available() && guard++<2048){       // bounded per call
        char c=(char)s_cli.read();
        s_lastData=now;
        if(c=='\r') continue;
        if(c=='\n'){ parseLine(s_line.c_str(),now); s_line=""; }
        else if(s_line.length()<512) s_line+=c;     // cap runaway lines (extra chars ignored till \n)
    }
    // Dead-link watchdog: APRS-IS sends a keepalive comment every ~20s, so a long
    // silence means we landed on a stale server (rotate pool) - drop it to reconnect.
    if(now-s_lastData>60000UL){ s_cli.stop(); s_lastTry=now; }
    dropStale(now);
}

void selectStep(int dir){
    if(g_count<=0) return;
    s_manual=true;
    s_selIdx=(((s_selIdx+dir)%g_count)+g_count)%g_count;
    strncpy(s_selName,g_b[s_selIdx].name,sizeof(s_selName));
}
void autoSelect(){ s_manual=false; }

Target current(uint32_t nowMs){
    (void)nowMs;
    // Re-anchor the sticky selection by name (the list reshuffles as balloons
    // come and go), then apply prefer-reachable like the aircraft tracker.
    int cur=-1;
    if(s_selName[0]) for(int i=0;i<g_count;i++) if(!strcmp(g_b[i].name,s_selName)){ cur=i; break; }
    if(s_manual){
        if(cur>=0){ s_selIdx=cur; return buildTarget(cur); }
        s_manual=false;
    }
    int bestReach=-1; double bestEl=-1e9;
    for(int i=0;i<g_count;i++)
        if(ServoHead::reachable((float)g_b[i].az,(float)g_b[i].el) && g_b[i].el>bestEl){ bestEl=g_b[i].el; bestReach=i; }
    bool curReach = cur>=0 && ServoHead::reachable((float)g_b[cur].az,(float)g_b[cur].el);
    if(curReach)            s_selIdx=cur;
    else if(bestReach>=0)   s_selIdx=bestReach;
    else if(cur>=0)         s_selIdx=cur;
    else {                                          // nothing sticky: most-overhead
        s_selIdx=0; double hi=-1e9;
        for(int i=0;i<g_count;i++) if(g_b[i].el>hi){ hi=g_b[i].el; s_selIdx=i; }
    }
    if(g_count>0) strncpy(s_selName,g_b[s_selIdx].name,sizeof(s_selName)); else s_selName[0]=0;
    return buildTarget(s_selIdx);
}

}  // namespace Balloon
