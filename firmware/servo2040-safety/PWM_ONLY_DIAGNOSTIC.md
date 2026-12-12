# PWM-only diagnostic

Servo 2040 channel 27 (`A1`) is repurposed as a temporary diagnostic command:

- `D3 1B 01 01 00`: enable PWM channels sequentially without asserting the relay GPIO
- `D3 1B 01 00 00`: disable all PWM channels

This isolates relay-control wiring from PWM/software behavior. It must not be treated as a production motion command. The relay remains low during this test.
