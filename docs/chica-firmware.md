# Chica-based ESP32-S3 Firmware

The firmware in `firmware/hiwonder-usb-host` uses the GPLv3 Chica Server gait and calibration core as its behavioral reference.

## Implemented baseline

- ESP32-S3 USB host and CDC-ACM discovery for Servo 2040 VID `0x2E8A`, PID `0x000A`
- Servo 2040 `D3` pulse and relay packet encoding
- Servo 2040 telemetry decoding for 18 channels, six touch inputs, current, and voltage
- Chica inverse kinematics, gait phase tables, swing trajectories, and pulse conversion
- Tripod and Chica gait IDs 5 through 10
- 10 ms controller loop and filtered Chica walk targets
- Safe gait-stop anchor draining
- Pulse clamps from 750 to 2250 microseconds
- Torque disabled at startup, on disconnect, on IK failure, and on low voltage
- Chica command parsing for `torque`, `walk*:turn,forward,animation`, `walkclear`, `clear`, and `ack`
- WPA2 SoftAP `Spooder` with Chica-compatible TCP control at `192.168.4.1:18711`
- TCP disconnect forces walk-stop and torque-off
- Hiwonder LCD status display for USB, torque, motion, battery, current, and faults
- Periodic diagnostic output over UART0

## Safety behavior

The firmware does not automatically enable torque when a Servo 2040 connects or when a walk target is accepted. Torque requires an explicit `torque` command. A TCP disconnect, USB disconnect, IK failure, or low-voltage fault forces torque off.

Do the first tests with the servo-power rail disabled. Confirm USB enumeration and telemetry before implementing or enabling operator commands.

## Network control

Connect a controller device to Wi-Fi SSID `Spooder` using password `spooder-safe`, then open TCP `192.168.4.1:18711`. The server accepts newline-terminated Chica commands. For example:

```text
ack
torque
walk2:0,0.2,0
walkclear
torque
bye
```

Do not issue `torque` or movement commands until the body is suspended and all servo calibration values are verified.

## Remaining work

- Touchscreen operator controls and configurable Wi-Fi credentials
- Text configuration persistence and strict validation
- Exact Chica stand, sit, block, calibration, set-pose, level, and quadruped transitions
- IMU leveling and watchdog/deadman input
- Hardware-in-loop verification with body suspended

## License

The imported gait and pulse-conversion sources are derived from `brownt12684/chica-server`, licensed under GPLv3. Its license is preserved as `firmware/hiwonder-usb-host/CHICA_SERVER_LICENSE.txt`. Distribution of firmware containing this code must comply with GPLv3 source and notice obligations.
