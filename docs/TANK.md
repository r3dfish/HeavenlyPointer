# Tank base — unlimited 360° azimuth

A collaboration add-on: mount Stack-chan on a **differential-drive tank** and the
pan servo is no longer the azimuth limit. The tank rotates the whole robot so the
target falls inside the pan arc; the **pan servo still does the fine aim** and the
tilt servo the elevation. Result: HeavenlyPointer can point **anywhere in the sky**,
including the arc that's currently behind the head.

```
  tank  = COARSE yaw   (brings the target within the pan servo's arc)
  pan   = FINE azimuth (precise aim + smooth tracking, unchanged)
  tilt  = elevation    (unchanged)
  compass (Compass + WMM) = heading feedback, read only when the tank is stopped
```

Opt-in and non-breaking: if you never call `TankAzimuth::begin()`, nothing changes.

## Hardware
- A **CyberBrick-style tracked base** with an ESP-NOW receiver running the tank
  control protocol in [`tank-protocol.md`](tank-protocol.md) (16-byte DRIVE frame,
  `left`/`right` −100..100, 400 ms failsafe deadman).
- Stack-chan mounted on it, facing "forward" along the tank's forward axis.
- Set `TANK_MAC` (and `TANK_TURN_SIGN` for your motor wiring) at the top of
  `TankAzimuth.cpp`.

## Channel (important)
ESP-NOW is 2.4 GHz-only and shares the Wi-Fi **station channel**. The tank listens
on **channel 1**, so put the 2.4 GHz AP on channel 1 and keep Stack-chan on 2.4 GHz
while the tank is in use. (Offline tracking from cache is unaffected — you can also
reconfigure the tank's channel to match your AP via the protocol's CONFIG message.)

## Wiring it in (3 lines)
In `setup()` after Wi-Fi is up:
```cpp
TankAzimuth::begin();
TankAzimuth::setPanReach(PAN_LIMIT_DEG);   // same value you pass to ServoHead::setLimits
```
In the tracking loop, just **before** `ServoHead::aimAt(az, el)`:
```cpp
float hdg; float tilt; float q;
bool have = TankAzimuth::settled() && Compass::readHeading(&hdg, &tilt, &q) && q > 40;
if (have) hdg += Wmm::declination(...);     // magnetic -> true, as you do elsewhere
float fwd = TankAzimuth::update(az, hdg, have);
ServoHead::setForwardBearing(fwd);          // tank-aware forward bearing
```
`ServoHead::aimAt()` / `reachable()` then work unchanged — they just see a forward
bearing that the tank keeps steering toward the target.

## One behavioral change to get the benefit
Today `Sky` only *selects* targets `ServoHead::reachable()` can hit. With the tank,
**let it select the best target regardless of the pan arc** (the tank will turn to
it) — e.g. gate selection on a full-circle reach, or skip the azimuth half of the
reach test, keeping the **elevation** limits. Without this the tank is never asked
to turn past the pan arc.

## Why step-and-settle (not a continuous loop)
The BMM150 magnetometer sits centimetres from the pan servo and the LEDs, and the
tank's drive motors add their own field — so heading is only trustworthy with the
tank **stopped**. `TankAzimuth` therefore spins a short burst → stops → lets it
settle → re-reads, converging over a few cycles, while the pan servo does the
continuous fine tracking in between. `settled()` tells you when a compass read is
valid. The tank is coarse on purpose; precision comes from the pan servo.

## Power & safety
- The tank runs on its **own battery** (drive motors); the CoreS3/servos still
  want USB for sustained tracking, as the README notes.
- Call `TankAzimuth::stop()` on standby/sleep, low battery, lost target, or any
  fault — it sends an immediate E-STOP; the tank also self-stops after 400 ms of
  silence.

## Status
**Proposal — not yet tested on hardware.** Gains/timings in `TankAzimuth.cpp`
(`KP`, burst limits, `SETTLE_MS`) are starting points to tune on the bench, and
`TANK_TURN_SIGN` must match the motor wiring. Opening as a PR so the tank side and
HeavenlyPointer can be brought up together.
