# Spooder

ESP32-S3 conversion of the [MakeYourPet hexapod](https://github.com/MakeYourPet/hexapod). This repo is a fork of it: the original mechanical baseline (STLs, STEP files, wiring diagrams, board configs) plus everything built on top to get the robot running on new hardware.

<img src="/Illustrations/yellow2.png" height="300" />

## Goal

Replace the Google Pixel with the Hiwonder ESP32-S3 Large Development Board while retaining the Pimoroni Servo 2040, the existing 18 analog servos, and the chassis geometry.

## Architecture

- **Hiwonder ESP32-S3**: main controller, gait generation, inverse kinematics, sensors, Wi-Fi, and connectivity
- **Servo 2040 (RP2040)**: 18-channel servo PWM, foot sensors, current/voltage sensing, and servo-power relay
- **USB CDC**: communication link using the Chica protocol over a USB host connection
- **Pixel calibration file**: source of joint mapping and per-servo calibration values (`config/`)

## Repository layout

| Path | What it is |
| :--- | :--------- |
| `STL/`, `STEP/`, `Metal Horn/`, `Chipo/`, `Illustrations/` | Mechanical baseline from MakeYourPet, including my revised femur/crossbar versions under `Metal Horn/STEP/3 Pt Femur/` |I have a much improved 2 part femur that uses the same pins for the feet sensors. The current revision in the rep also works well. 
| `chica-config-2040.txt`, `chica-config-pololu.txt` | Board geometry and servo calibration for the two controller families |
| `firmware/hiwonder-usb-host/` | ESP32-S3 firmware (ESP-IDF / PlatformIO): USB host, Chica gait core, TCP control, Wi-Fi station config with persistence, LCD status, web dashboard, Servo 2040 UF2 updater |
| `firmware/servo2040-safety/` | Servo 2040 firmware (Pico SDK), based on [EddieCarrera/chica-servo2040-simpleDriver](https://github.com/EddieCarrera/chica-servo2040-simpleDriver) at `b839190`, plus safety changes: boot-off outputs, comms watchdog, relay settling, sequential PWM enable (see [SAFETY_CHANGES.md](firmware/servo2040-safety/SAFETY_CHANGES.md)) |
| `docs/` | Firmware behavior, migration plan, USB wiring constraint, hardware notes and bring-up logs |
| `config/` | Servo calibration carried over from the Pixel app (`pixel-chica.config`, `servos.csv`) |
| `tests/` | Python tests for the Servo 2040 packet protocol and UF2 handling |
| `reference/esp32-s3-board/` | Hiwonder board parameters, diagrams, and datasheets (trimmed from the vendor bundle; the full ~1.3 GB bundle stays local) |

## The wiring situation

The short version: both Type-C connectors on this build are USB *device* ports, so a plain C-to-C cable gives two devices and no host mode. The Hiwonder connector advertises itself as a sink (5.1k pull-downs on both CC pins), while its data lines reach the ESP32-S3 native `USB_DP`/`USB_DN` through 22-ohm resistors. Details, the safe prototype connection, and a wiring diagram live in [docs/usb-connection.md](docs/usb-connection.md) and [docs/usb-host-wiring.svg](docs/usb-host-wiring.svg); board pin crops and schematics are under [docs/hardware/](docs/hardware/).

## Firmware status

The ESP32-S3 firmware identifies the Servo 2040 by USB VID/PID (`0x2E8A:0x000A`), reads telemetry, runs the Chica gait and pulse-conversion core, serves Chica-compatible TCP control on `192.168.4.1:18711`, persists Wi-Fi credentials across reboots, and can push UF2 firmware to the Servo 2040. Torque stays off until an explicit command; disconnects, IK failures, and low voltage force it off. Full behavior notes in [docs/chica-firmware.md](docs/chica-firmware.md), staged plan in [docs/migration-plan.md](docs/migration-plan.md).

The Servo 2040 safety firmware is built but not yet flashed: the board was not reachable in BOOTSEL mode at the time. Baseline and calibration UF2s are kept in `firmware/servo2040-safety/` (`original-chica-servo2040-v0.0.1.uf2`, `servoCalibration/servoCalibration.uf2`).

## Related repos

- [brownt12684/chica-server](https://github.com/brownt12684/chica-server) — reconstruction of the Chica Server Android app; protocol and gait reference for this project
- [MakeYourPet/hexapod](https://github.com/MakeYourPet/hexapod) — upstream hardware repo (fork parent)

## Building

- **ESP32-S3**: PlatformIO project in `firmware/hiwonder-usb-host` (`platformio.ini`, 16 MiB partition table).
- **Servo 2040**: Pico SDK + ARM GCC; `firmware/servo2040-safety/build-safe-msvc.cmd` shows the working Windows/MSVC+Ninja invocation (machine-specific paths).

## License

MIT, inherited from the upstream hexapod repo. The Chica gait core in the ESP32-S3 firmware follows the GPLv3 Chica Server reference.
