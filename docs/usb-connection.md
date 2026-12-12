# Servo 2040 USB Connection

## What works in software

The connected Servo 2040 enumerates as:

- VID: `0x2E8A`
- PID: `0x000A`
- CDC interface: class `0x02`, subclass `0x02`
- Product/interface description: `Board CDC`

It responds to the existing Chica `GET` protocol over USB CDC. No Servo 2040 firmware change is needed when the ESP32-S3 acts as the USB host.

## Hiwonder port constraint

Use the Hiwonder Type-C port labelled in the schematic as supporting power and communication. Its data lines connect through 22-ohm resistors to the ESP32-S3 native `USB_DP` and `USB_DN` pins.

However, the same schematic shows 5.1-kilohm pull-down resistors on both Type-C CC pins. That advertises the Hiwonder connector as a USB sink/device. The Servo 2040 Type-C connector is also a USB device connector. A normal USB-C-to-USB-C cable therefore connects two devices and should not establish host mode.

## Safe prototype connection

Use an interconnect that deliberately provides host topology:

1. Hiwonder native USB D+ to Servo 2040 D+.
2. Hiwonder native USB D- to Servo 2040 D-.
3. Common ground.
4. Provide regulated 5 V to Servo 2040 VBUS from one source only.
5. Do not connect the Hiwonder CH340 programming Type-C port to the Servo 2040.
6. Do not connect USB VBUS between independently powered boards until the power paths are verified.

A USB breakout or purpose-built adapter is preferable for the first test because it exposes D+, D-, GND, and VBUS independently. An ordinary passive C-to-C cable is not sufficient with the documented CC wiring.

## Power warning

The Servo 2040 servo rail can carry high current and must remain on its existing fused supply. USB VBUS is for the Servo 2040 logic/USB connection, not for powering the 18 servos. Avoid backfeeding the Hiwonder 5 V regulator, the Servo 2040 regulator, or a connected computer.

## First validation firmware

`firmware/hiwonder-usb-host` performs a read-only test:

1. Starts the ESP32-S3 USB host stack.
2. Waits for VID `0x2E8A`, PID `0x000A`.
3. Opens CDC interface zero.
4. Sends `C7 00 1A`, requesting all 26 readable values.
5. Prints 18 servo pulse values, six touch values, current, and voltage.
6. Never sends the `D3` SET command.

Successful output ends with:

```text
Read-only USB validation passed; no SET command was sent
```

## Build and flash

Install ESP-IDF 5.2 or newer, then run from `firmware/hiwonder-usb-host`:

```sh
idf.py set-target esp32s3
idf.py build
idf.py -p <HIWONDER_PROGRAMMING_PORT> flash monitor
```

Flash and monitor through the Hiwonder CH340 programming port. Connect the Servo 2040 to the separate native USB port only after the ESP32-S3 firmware is running.
