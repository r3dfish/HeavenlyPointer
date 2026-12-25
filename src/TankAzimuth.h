// ============================================================================
//  TankAzimuth.h  -  Coarse 360deg azimuth for HeavenlyPointer via a tracked base.
//
//  HeavenlyPointer aims with a pan/tilt servo head, so azimuth is limited to the
//  pan servo's arc (ServoHead::setLimits / reachable()). Mounting Stack-chan on a
//  differential-drive tank adds UNLIMITED azimuth: the tank rotates the whole
//  robot so the target falls inside the pan arc, then the pan servo does the fine
//  aim and the tilt servo the elevation. Full sky, no blind arc behind the head.
//
//  Division of labour:
//     tank  = COARSE yaw (gets target within the pan arc)
//     pan   = FINE azimuth (precise final aim + smooth tracking)
//     tilt  = elevation (unchanged)
//     compass (Compass::readHeading + WMM) = heading feedback, read when stopped
//
//  This module is self-contained (no HeavenlyPointer headers) and talks to the
//  CyberBrick tank over ESP-NOW. Wire it into the main loop in 3 lines - see
//  docs/TANK.md. Opt-in: nothing here runs unless begin() is called.
//
//  Link layer: CyberBrick tank ESP-NOW protocol v1 (docs/tank-protocol.md).
// ============================================================================
#pragma once
#include <Arduino.h>

namespace TankAzimuth {

    // Init the ESP-NOW link to the tank. Call AFTER WiFi.mode(WIFI_STA) is set
    // (HeavenlyPointer is already in STA mode by the time it tracks). ESP-NOW is
    // 2.4 GHz-only and shares the station channel, so the 2.4 GHz AP must be on
    // the tank's channel (default 1) - see docs/TANK.md "Channel".
    void begin();

    // Call every loop while tracking.
    //   targetAzDeg   : desired azimuth of the target, 0=N..360 (from Sky).
    //   headingTrueDeg: the robot's current TRUE heading (Compass magnetic +
    //                   WMM declination). Only read/trusted when settled()==true.
    //   haveHeading   : false if the compass read was unusable this tick.
    // Returns the bearing the face now points when the pan servo is centered;
    // feed it straight into ServoHead::setForwardBearing(...).
    float update(float targetAzDeg, float headingTrueDeg, bool haveHeading);

    // True when the tank is stopped and its heading has settled (magnetically
    // quiet): the ONLY time Compass::readHeading() is trustworthy, because the
    // drive motors and the pan servo perturb the BMM150. Read the compass and
    // pass it into update() only while this is true.
    bool settled();

    // Immediately stop the tracks (sends E-STOP + zero). Call on sleep/standby,
    // low battery, loss of target, or any fault. Safe to call every tick.
    void stop();

    // Tell the controller the pan servo's half-arc (deg) so it only spins the
    // tank when a target is actually out of the servo's reach. Mirror whatever
    // you pass to ServoHead::setLimits(panLimitDeg, ...). Default 55.
    void setPanReach(float panLimitDeg);
}
