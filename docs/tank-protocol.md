# CyberBrick Tank — ESP-NOW control protocol v1

Tank receiver = CyberBrick Core (ESP32-C3, MicroPython).
Sender = Stack-chan (M5/ESP32) or any ESP32 with ESP-NOW.

- **Tank MAC (unicast target):** `80:F1:B2:25:CF:7C`
- **WiFi channel:** `1` (both ends must match; configurable)
- **Encryption:** none
- Byte order: **little-endian**. All multi-byte binary fields little-endian.
- Every frame starts with `MAGIC = 0xC7`, then a `TYPE` byte. Non-matching
  frames are ignored.

The sender does **not** need to be pre-registered on the tank to drive it
(the tank receives from anyone). The tank only needs the sender added as a
peer to send telemetry back — it does that automatically when it gets a QUERY.

---

## TYPE 0x01 — DRIVE  (realtime, send ~50 Hz)

Fixed **16 bytes**. C struct (packed) / MicroPython `struct` fmt `<BBBBbbBBBBBBBBBB`:

| off | type | field       | notes |
|----:|------|-------------|-------|
| 0   | u8   | magic       | `0xC7` |
| 1   | u8   | type        | `0x01` |
| 2   | u8   | seq         | rolling counter (debug/telemetry; tank ignores) |
| 3   | u8   | flags       | bit0 = **E-STOP** (force motors off) |
| 4   | i8   | left        | **−100..100** %, + = forward |
| 5   | i8   | right       | **−100..100** %, + = forward |
| 6   | u8   | front_mode  | *manual scene only* — per-zone mode (see modes) |
| 7   | u8   | front_r     | front custom colour R |
| 8   | u8   | front_g     | front custom colour G |
| 9   | u8   | front_b     | front custom colour B |
| 10  | u8   | back_mode   | *manual scene only* |
| 11  | u8   | back_r      | back custom colour R |
| 12  | u8   | back_g      | back custom colour G |
| 13  | u8   | back_b      | back custom colour B |
| 14  | u8   | param       | flash period, **10 ms units** (e.g. 15 = 150 ms); 0 = scene default |
| 15  | u8   | **scene**   | whole-vehicle light mode (see scenes) |

**Failsafe:** if no DRIVE frame arrives for `failsafe_ms` (default 400 ms) the
tank stops the motors (hard deadman runs in a 1 kHz timer, independent of the
main loop). Lights stay on. So **keep streaming** drive frames while active —
send left=right=0 to sit still, don't just stop sending.

### Scenes (byte 15) — the normal way to pick lights
| val | name          | behaviour |
|----:|---------------|-----------|
| 0   | MANUAL        | use the per-zone `front_mode`/`back_mode` + colours below |
| 1   | DRIVE         | **headlights**: front white, back red (default at power-on) |
| 2   | POLICE        | **siren**: front & back swap red↔blue (`param` or 150 ms) |
| 3   | CAUTION       | all four blink **amber** (`param` or 400 ms) |
| 4   | OFF           | all off |
| 5–255 | reserved    | falls back to DRIVE |

Default front/back colours (white/red) are configurable (see CONFIG).

### Per-zone modes (bytes 6 / 10) — only when scene = MANUAL
| val | mode     | uses colour? |
|----:|----------|--------------|
| 0   | DEFAULT  | no — uses configured front/back colour |
| 1   | OFF      | no |
| 2   | SOLID    | yes |
| 3   | BLINK    | yes (`param`) |
| 4   | BREATHE  | yes (`param`) |
| 5   | POLICE   | no (red/blue alternate within the zone) |
| 6   | HAZARD   | no (amber blink) |
| 7   | KEEP     | leave this zone's current effect unchanged |

Zone index map (physical): front = LEDs {front-L, front-R}, back = {back-L, back-R}.

---

## TYPE 0x02 — CONFIG  (settings, on demand; persisted)

`magic(0xC7) type(0x02) seq flags` then a **UTF-8 JSON** body with any subset
of the settings keys. Only the keys present are changed; saved to `/tank.cfg`
on the Core so they survive reboot.

Settings keys:
- `channel` (int, WiFi ch — needs reboot), `led_port` (20/21 — needs reboot)
- `left_port`/`right_port` (1 or 2), `inv_l`/`inv_r` (0/1)
- `max_speed` (1..100 %), `deadzone` (%), `failsafe_ms` (int)
- `brightness` (0..255), `front_rgb` [r,g,b], `back_rgb` [r,g,b]
- `fs_led_blink` (0/1 — blink rear red on link loss)

Control keys (not stored): `_save` (default true), `_reboot` (default false —
set true after changing `channel`/`led_port`).

Example body (set 60 % speed cap, warmer headlights, no persistence):
`{"max_speed":60,"front_rgb":[255,220,180],"_save":false}`

---

## TYPE 0x03 — QUERY  (request telemetry)

`magic(0xC7) type(0x03) seq` (3 bytes). The tank replies to the sender's MAC
with a **UTF-8 JSON** string:

`{"t":"tank","up":<secs>,"fs":<0|1>,"estop":<0|1>,"l":<left>,"r":<right>,"cfg":{...}}`

(The tank auto-adds the sender as a peer to send this.) Use it to read current
settings before sending a CONFIG tweak, and to check link/failsafe state.
