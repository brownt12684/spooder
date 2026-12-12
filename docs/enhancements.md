# Spooder Enhancements Tracker

Living tracker for features we want to build. Each entry gets a status, the
hardware it needs (present on the board vs. missing), and what unblocks it.

Status legend: `planned` / `in progress` / `blocked` / `done`.

---

## Missions

Missions are the unit of "what is Spooder doing today". The long-term goal is
that a mission is **data on the SD card**, not a firmware rebuild: the ESP32-S3
reads a manifest, loads gait/waypoint/schedule/camera config from it, and runs.

### M1 — Cat deterrent (daytime kitchen patrol)

Spooder patrols the kitchen counter during daylight hours with a squirt gun on
the camera gimbal; when the cat gets on the counter, it squirts it.

| Piece | Hardware today? | Notes |
| --- | --- | --- |
| Camera | Partially — display has a `CameraButton` that says "CAMERA NOT ENABLED" | Needs a real camera module + driver on ESP32-S3 |
| Gimbal (pan/tilt) | Missing | S.BUS x2 and the MW315GD001A PWM board (J13..J16) can drive 2 servos; or reuse leg PWM channels |
| Squirt gun actuator | Missing | Servo-triggered squeeze bottle, or a small pump + valve on a GPIO/PWM channel |
| Cat detection | Missing | Camera frame diff / motion blob is enough to start; no ML needed for v1 |
| Daytime schedule | Missing | RTC or NTP time; `display_status` already shows clock-ish info |
| Patrol path | Missing | Waypoint list in the mission manifest, walked by the existing gait core (`chica/apk_model`) |

**v1 cut:** fixed patrol loop on the counter + motion-triggered squirt, no
camera identity. Everything else is incremental.

### M2 — Autonomous patrol (walk the house, catalog what it sees)

Spooder walks a route through the house and records what it sees and where.

| Piece | Hardware today? | Notes |
| --- | --- | --- |
| Route / waypoints | Missing | Manifest-driven; reuse TCP 18711 command set for ad-hoc routes |
| Catalog storage | **SD card slot exists** (TF, 4-wire SPI on the Hiwonder board) | Nothing mounted yet — see S3 below |
| Image capture + tagging | Partially (camera not enabled yet) | JPEG per stop + text label; store on SD |
| Localization | Missing at first | Start with "room = waypoint index"; UWB or visual markers later |
| Battery policy | **VBAT ADC present** (GP101 divider) | Low-voltage rule already exists in `chica_controller` (torque off); extend to "return to dock" |

### M3 — SteamDeck control mode

The SteamDeck becomes the ground station for waypoint missions and manual
control.

| Piece | Hardware today? | Notes |
| --- | --- | --- |
| Link | **TCP 18711 already exists** (Chica-compatible, SoftAP `Spooder` / `spooder-safe`) | Commands: `torque`, `walk*:turn,forward,animation`, `walkclear`, `clear`, `ack`, `bye` |
| Ground-station app | Missing | Sibling project `../steamdeck`; a small Python/SDL or web UI is enough to start |
| Waypoint editor | Missing | Draw route on a floorplan map, push as manifest over TCP or SD |
| Manual control | Partially | `walk*` commands cover turn/forward; add strafe/rotate-in-place and speed ramps |
| Telemetry display | Partially | `/api/status` JSON already carries servo/torque/walking/fault/voltage/current + 6 legs |

---

## Suggestions (grounded in current gaps)

### S1 — Build/version info on both firmwares, surfaced via `/api/status`

Nothing on either side reports a version: no build info, no git sha, nothing in
the status JSON. This blocks "which firmware is running" checks for OTA and for
mission manifests ("this mission needs ESP >= 1.3").

- Add `version.h` generated at build time (git describe + date) to both
  `hiwonder-usb-host` and `servo2040-safety`.
- Expose in `/api/status` and in the Servo 2040 protocol GET reply.
- **Do this first** — every other item below depends on knowing versions.

### S2 — ESP32-S3 OTA (app0/app1 + otadata + rollback)

Today the ESP only updates over PlatformIO/USB: `partitions.csv` is a single
`factory` app at 0x400000, no `otadata`, no `esp_https_ota`. The 2040 side is
already effectively "OTA" via the UF2/BOOTSEL push path in `servo_updater.cpp`.

- Partition change: `otadata` + two app slots. Current firmware.bin is ~1.27 MB,
  so two slots fit in 16 MB with room for a data partition.
- Add `/api/ota` (upload or URL) reusing the chunked-upload pattern from
  `/api/servo-uf2`.
- Rollback on boot-failure counter; report version via S1.

### S3 — SD card module: logs, missions, images

The TF slot is on the board (4-wire SPI, page 4 of the schematic) but nothing
is mounted. Meanwhile a **12 MiB `storage` spiffs partition is declared and
never used**, and NVS holds only config (`chica_config`, `wifi_ssid`,
`wifi_password`).

- Mount FAT on the TF card (ESP-IDF `esp_vfs_fat` + sdspi; Pimoroni `sdcard`
  driver and `fatfs` are already vendored under `firmware/servo2040-safety/drivers/`
  for reuse).
- Layout: `/missions/*.json`, `/logs/YYYY-MM-DD.log`, `/photos/`.
- Keep NVS for config; SD for everything bulky.
- Graceful degradation: no card = robot still boots and runs the last mission.

### S4 — Mission manifest format (data-driven missions)

The mechanism that makes M1/M2/M3 cheap: one JSON schema describing gait,
waypoints, schedule, camera behavior, and safety limits.

```json
{
  "name": "cat-deterrent",
  "version": 1,
  "requires": { "esp": ">=1.3", "servo2040": ">=1.1" },
  "schedule": { "start": "08:00", "end": "20:00" },
  "patrol": { "waypoints": [...], "loop": true },
  "camera": { "enabled": true, "trigger": "motion" },
  "safety": { "low_voltage_torque_off": 6.4 }
}
```

- Validated against S1 versions so a bad card cannot brick the robot.
- Selected by name over TCP or from a `current.json` pointer on the SD card.

### S5 — Structured logging with retrieval

Logging today is `ESP_LOG*` to console UART0 at 115200 only: no ring buffer, no
file, no level control, nothing retrievable over the network. Two bring-up logs
exist as static files in `docs/bringup/`.

- Ring buffer of recent lines in RAM + flush to SD (S3) and/or the spiffs
  partition.
- `/api/logs?tail=200` and a log-level switch at runtime.
- Note: `web_dashboard.cpp` caps httpd at **10 handlers and all 10 are used** —
  raising that ceiling is part of this item.

### S6 — Real RC/gimbal control via S.BUS + PWM board

The board has S.BUS x2 (level-shifted) and the MW315GD001A servo controller
(SWCLK/SPI + PWM0..PWM4 on J13..J16), plus an XL9555 I/O expander, KEY x4 and a
buzzer. None of it is wired into firmware yet.

- S.BUS input = manual override alongside TCP control (M3).
- PWM board = gimbal + squirt actuator for M1 without stealing leg channels.
- XL9555/KEY/BEEP = local UI (mode select, mission confirm) with no PC attached.

### S7 — Battery and power policy

VBAT ADC is read and shown; the low-voltage torque-off rule exists in
`chica_controller`. Extend it into a real policy:

- Thresholds: warn → slow down → torque off → "return to dock" (M2).
- Log voltage curve per mission (S3/S5) so runtime estimates get honest.
- Charge-state awareness if the charger status pin is reachable.

---

## Things to consider while crafting this tracker

1. **Data-driven vs. rebuilt missions.** Decide early whether missions are
   manifests (S4) or firmware variants. Everything in M1..M3 gets cheaper if it
   is data; getting it wrong means rewriting each mission as code.
2. **Storage budget.** 12 MiB spiffs sits unused, SD capacity is unknown until a
   card is inserted, and the Servo 2040 has only 2 MB flash and **no SD slot**.
   Mission data belongs on the ESP32-S3 side; plan how it reaches the 2040 over
   USB if it ever needs to.
3. **Versioning before OTA.** S1 is a prerequisite for S2 and S4. Without
   version strings there is no way to validate "what is running" or reject a bad
   manifest.
4. **Safety interlocks must survive every mission.** Torque-off rules, the 1 s
   servo watchdog, re-arm, and pulse clamps (750-2250 us) are in firmware today;
   a mission file should not be able to turn them off.
5. **Camera cost vs. the gait loop.** The gait core runs on a ~10 ms deadline.
   Frame capture/inference must not sit in that path — put it on its own task or
   the 2040, and measure before adding ML.
6. **Power and thermals on long patrols.** M2 is hours, not minutes: battery
   curve (S7), servo heat under sustained walk, and squirt-gun refills are all
   mission-length constraints.
7. **Testability without servos powered.** The existing bench pattern (PWM-only
   diagnostic mode, `X-Servo-Power-Off` confirmation in the updater) should stay
   usable for every new feature, or each change needs a full rebuild-and-walk.
8. **A bad SD card must not brick the robot.** Last-known-good mission cached in
   NVS/spiffs; manifest schema version checked against S1; boot falls back.
9. **Handler ceiling.** `max_uri_handlers = 10` is exactly full today. Any new
   endpoint (logs, missions, OTA) needs the bump — track it so it is not a
   surprise mid-feature.
10. **One mission per release vs. all at once.** M1 is the smallest slice with
    real payoff; sequence S1 -> S3 -> S4 -> M1 rather than building M2/M3 first.

---

## Sequencing (proposed)

| Order | Item | Why here |
| --- | --- | --- |
| 1 | S1 version info | Prerequisite for everything below |
| 2 | S3 SD card module | Unlocks logs, missions, photos |
| 3 | S5 logging + handler bump | Makes field debugging possible |
| 4 | S4 manifest format | Turns missions into data |
| 5 | M1 cat deterrent | First real mission, smallest slice |
| 6 | S2 ESP OTA | Safe updates once manifests exist |
| 7 | M3 SteamDeck mode | Ground station on top of TCP 18711 |
| 8 | M2 autonomous patrol | Biggest mission, needs all of the above |