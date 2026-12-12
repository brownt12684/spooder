# Hiwonder ESP32-S3 Migration Plan

## Scope

The Hiwonder ESP32-S3 Large Development Board replaces the Google Pixel as the main controller. The Servo 2040 remains installed and continues to drive the existing 18 analog servos.

## Responsibilities

### Hiwonder ESP32-S3

- Six-leg inverse kinematics
- Gait and body-pose generation
- Servo calibration loaded from project configuration
- Wi-Fi and Bluetooth control
- IMU, camera, audio, and other onboard peripherals
- Safety state machine and communication watchdog

### Servo 2040

- 18 synchronized PWM outputs
- Six foot-switch inputs
- Servo current and voltage measurements
- Servo-power relay output
- Existing Chica packet protocol

## Initial communication path

USB CDC is the first implementation because it preserves the currently installed Servo 2040 firmware. The ESP32-S3 runs Espressif's USB Host Library and CDC-ACM class driver, then sends the same binary packets previously sent by the Pixel.

The Hiwonder native USB port is electrically connected to the ESP32-S3 USB peripheral, but its Type-C CC resistors advertise device/sink mode. Follow [usb-connection.md](usb-connection.md); do not assume a passive C-to-C cable can connect the two device-wired ports.

UART remains a fallback. It requires new Servo 2040 firmware that uses exposed RP2040 UART pins or repurposed headers.

## Protocol

Commands are binary:

- `0xC7`, start index, count: read values
- `0xD3`, start index, count, followed by two 7-bit bytes per value: set values

Readable/writable indices are:

- 0 to 17: servo pulse widths in microseconds
- 18 to 23: touch inputs
- 24: current
- 25: voltage
- 26: relay or servo-enable output for SET operations
- 27 and 28: auxiliary outputs for SET operations

The connected firmware does not return a GET value for index 26. The initial firmware sends only `C7 00 1A`, which reads indices 0 through 25. Motion and relay enable are intentionally absent.

## Calibration

Servo mapping and calibration are not stored persistently on the Servo 2040. They were loaded from the Pixel's `chica-config-2040.txt`. Preserve that file and migrate its values into the ESP32-S3 configuration before implementing motion.

The original mapping is recorded in `config/servos.csv`. Its current values are reference defaults and must be replaced with the calibrated values from the Pixel configuration if they differ.

## Original mechanical constants

- Coxa length: 43 mm
- Femur length: 80 mm
- Tibia length: 134 mm
- Front left to front right coxa centers: 126 mm
- Front left to rear left coxa centers: 167 mm
- Middle left to middle right coxa centers: 163 mm
- Leg connection Z: -10 mm
- Sitting endpoint Z: -40 mm
- Coxa attachment angle: -8 degrees
- Femur attachment angle: 35 degrees
- Tibia attachment angle: 68 degrees

## Safety requirements

- Provide a physical emergency stop that removes servo power without relying on firmware.
- Fuse board and servo branches independently.
- Keep servo power disabled during USB enumeration and protocol development.
- Reject out-of-range pulse widths before sending SET packets.
- Require a complete neutral-pose packet before enabling the relay.
- On communication timeout, stop trajectory generation and transition to the configured safe state.
- Avoid USB VBUS backfeed between independently powered boards or a connected computer.

## Staged bring-up

1. Build and flash the read-only USB host firmware.
2. Establish USB host wiring with servos unpowered.
3. Confirm enumeration of VID `0x2E8A`, PID `0x000A`.
4. Confirm a complete 26-value response to `C7 00 1A`.
5. Copy the Pixel calibration file into the project and verify all 18 mappings.
6. Add a Servo 2040 client API with pulse-range validation and no relay enable.
7. Test one unloaded servo with the body supported.
8. Add atomic 18-servo pose updates and explicit relay enable sequencing.
9. Implement inverse kinematics and a low-speed tripod gait.
10. Test watchdog, disconnect, brownout, and emergency-stop behavior.
