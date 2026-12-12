# Servo 2040 safety changes

This firmware preserves the existing Chica `D3`/`C7` protocol and adds:

- Relay and PWM outputs forced off during boot
- One-second valid-command/USB communication watchdog
- Immediate relay and PWM shutdown on timeout or disconnect
- Explicit off/on re-arm requirement after watchdog shutdown
- 100 ms relay settling time before PWM starts
- Sequential PWM enable, one channel every 50 ms
- Servo targets remain stageable while outputs are disabled

The staged enable reduces simultaneous movement, but it does not prevent the servo electronics from receiving rail power together and does not replace correctly sized power distribution or a physical emergency stop.

Build requires the Pico SDK and an ARM GNU embedded toolchain. The code is prepared but not flashed because the Servo 2040 is not currently connected to the PC in BOOTSEL mode.
