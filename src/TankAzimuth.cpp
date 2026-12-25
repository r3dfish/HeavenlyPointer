// ============================================================================
//  TankAzimuth.cpp  -  see TankAzimuth.h
//
//  Control strategy: STEP-AND-SETTLE.  We cannot trust the magnetometer while
//  the tracks are moving (motor fields) or while the pan servo holds torque, and
//  the tank has no odometry - so instead of a continuous closed loop we:
//     1. (ALIGNED)  read a clean heading, decide if the target is out of pan
//                   reach; if so, start a proportional spin burst toward it.
//     2. (TURNING)  spin for the burst, streaming at 50 Hz to feed the tank's
//                   400 ms failsafe deadman, then stop.
//     3. (SETTLING) hold still until motion + magnetics settle, then re-read.
//  Each cycle converges the heading; the pan servo does the fine/continuous aim
//  in between. Coarse tank + fine servo = full-sky pointing.
//
//  !! UNTESTED ON HARDWARE !! The gains / timings below are starting points.
//  Tune KP, the burst limits and SETTLE_MS on the bench, and set TANK_TURN_SIGN
//  for your motor wiring (see "+err should rotate the face toward +azimuth").
// ============================================================================
#include "TankAzimuth.h"
#include <esp_now.h>
#include <string.h>
#include <math.h>

// ---- CyberBrick tank link (protocol v1) ------------------------------------
static const uint8_t TANK_MAC[6] = {0x80, 0xF1, 0xB2, 0x25, 0xCF, 0x7C};
#define TANK_CHANNEL   1          // peer ch 0 = follow STA; AP must be on this ch
static const uint8_t MAGIC = 0xC7, T_DRIVE = 0x01;
enum { SCENE_DRIVE = 1 };

typedef struct __attribute__((packed)) {
    uint8_t magic, type, seq, flags;          // flags bit0 = E-STOP
    int8_t  left, right;                        // -100..100
    uint8_t front_mode, front_r, front_g, front_b;
    uint8_t back_mode,  back_r,  back_g,  back_b;
    uint8_t param, scene;
} drive_t;                                      // 16 bytes

// ---- tuning (bench-tune) ---------------------------------------------------
#define TANK_TURN_SIGN  (+1)       // flip to -1 if the tank turns the wrong way
static float    PAN_REACH       = 55.0f;   // pan servo half-arc (deg)
static float    REACH_MARGIN    = 6.0f;    // start turning a bit before the edge
static float    ALIGN_TOL       = 6.0f;    // "close enough"; pan trims the rest
static float    KP              = 1.1f;    // deg error -> % track speed
static int      TURN_MIN        = 20;      // min % to overcome track stiction
static int      TURN_MAX        = 45;      // cap % for controllability
static uint32_t BURST_MS_PER_DEG = 9;      // spin-burst length vs. error
static uint32_t BURST_MIN_MS    = 60;
static uint32_t BURST_MAX_MS    = 450;
static uint32_t SETTLE_MS       = 400;     // mechanical + magnetic settle time

// ---- state -----------------------------------------------------------------
enum St { ST_ALIGNED, ST_TURNING, ST_SETTLING };
static St       g_state   = ST_ALIGNED;
static float    g_forward = 0.0f;          // best-known forward bearing (deg true)
static int8_t   g_curL = 0, g_curR = 0;    // current streamed command
static uint8_t  g_seq  = 0;
static uint32_t g_tStream = 0, g_tBurstEnd = 0, g_tStop = 0;
static bool     g_up = false;

static float wrap180(float d) { while (d > 180) d -= 360; while (d < -180) d += 360; return d; }

static void setCmd(int l, int r) {
    if (l >  100) l =  100; if (l < -100) l = -100;
    if (r >  100) r =  100; if (r < -100) r = -100;
    g_curL = (int8_t)l; g_curR = (int8_t)r;
}

// stream the current command at 50 Hz so the tank's deadman never trips
static void streamTick() {
    uint32_t now = millis();
    if (now - g_tStream < 20) return;
    g_tStream = now;
    drive_t f = {};
    f.magic = MAGIC; f.type = T_DRIVE; f.seq = g_seq++;
    f.flags = (g_curL == 0 && g_curR == 0) ? 0x00 : 0x00;  // normal drive frames
    f.left = g_curL; f.right = g_curR;
    f.scene = SCENE_DRIVE;
    esp_now_send(TANK_MAC, (const uint8_t*)&f, sizeof(f));
}

void TankAzimuth::begin() {
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, TANK_MAC, 6);
    p.channel = 0;            // 0 = current STA channel (AP must be tank channel)
    p.encrypt = false;
    if (esp_now_init() == ESP_OK) {
        esp_now_del_peer(TANK_MAC);
        esp_now_add_peer(&p);
        g_up = true;
    }
    setCmd(0, 0);
    g_state = ST_ALIGNED;
}

void TankAzimuth::setPanReach(float panLimitDeg) { PAN_REACH = panLimitDeg; }

bool TankAzimuth::settled() { return g_state == ST_ALIGNED; }

void TankAzimuth::stop() {
    setCmd(0, 0);
    g_state = ST_ALIGNED;
    if (!g_up) return;
    // send an explicit E-STOP frame immediately (don't wait for the 50 Hz tick)
    drive_t f = {};
    f.magic = MAGIC; f.type = T_DRIVE; f.seq = g_seq++;
    f.flags = 0x01; f.left = 0; f.right = 0; f.scene = SCENE_DRIVE;
    esp_now_send(TANK_MAC, (const uint8_t*)&f, sizeof(f));
}

float TankAzimuth::update(float targetAzDeg, float headingTrueDeg, bool haveHeading) {
    if (!g_up) return g_forward;
    uint32_t now = millis();

    switch (g_state) {
        case ST_ALIGNED: {
            if (haveHeading) g_forward = headingTrueDeg;   // trust compass only here
            float err = wrap180(targetAzDeg - g_forward);
            if (fabsf(err) > (PAN_REACH - REACH_MARGIN)) {
                // plan a proportional spin burst toward the target
                int spd = (int)(KP * fabsf(err));
                if (spd < TURN_MIN) spd = TURN_MIN;
                if (spd > TURN_MAX) spd = TURN_MAX;
                uint32_t dur = (uint32_t)(fabsf(err) * BURST_MS_PER_DEG);
                if (dur < BURST_MIN_MS) dur = BURST_MIN_MS;
                if (dur > BURST_MAX_MS) dur = BURST_MAX_MS;
                int dir = (err > 0 ? +1 : -1) * TANK_TURN_SIGN;
                setCmd(+spd * dir, -spd * dir);            // spin in place
                g_tBurstEnd = now + dur;
                g_state = ST_TURNING;
            } else {
                setCmd(0, 0);                              // in reach: pan aims it
            }
            break;
        }
        case ST_TURNING:
            if (now >= g_tBurstEnd) { setCmd(0, 0); g_tStop = now; g_state = ST_SETTLING; }
            break;
        case ST_SETTLING:
            setCmd(0, 0);
            if (now - g_tStop > SETTLE_MS) g_state = ST_ALIGNED;  // re-read next tick
            break;
    }

    streamTick();
    return g_forward;
}
