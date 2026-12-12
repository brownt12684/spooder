import pathlib
import unittest


GET_COMMAND = 0xC7
SET_COMMAND = 0xD3
MAX_VALUES = 26


def build_get_request(start_index, count):
    return bytes((GET_COMMAND, start_index, count))


def build_pulse_frame(pulses):
    if len(pulses) != 18:
        raise ValueError("expected 18 pulses")
    frame = bytearray((SET_COMMAND, 0, 18))
    for pulse in pulses:
        if not 500 <= pulse <= 2500:
            raise ValueError("pulse outside protocol range")
        frame.extend((pulse & 0x7F, (pulse >> 7) & 0x7F))
    return bytes(frame)


def decode_response(response):
    if len(response) < 3 or response[0] != GET_COMMAND:
        raise ValueError("invalid response header")
    count = response[2]
    if not 1 <= count <= MAX_VALUES:
        raise ValueError("invalid response count")
    expected_length = 3 + count * 2
    if len(response) != expected_length:
        raise ValueError("invalid response length")
    return [
        (response[3 + index * 2] & 0x7F)
        | ((response[4 + index * 2] & 0x7F) << 7)
        for index in range(count)
    ]


class Servo2040ProtocolTests(unittest.TestCase):
    def test_read_all_request_uses_readable_fields_only(self):
        self.assertEqual(build_get_request(0, 26), bytes.fromhex("c7 00 1a"))

    def test_connected_board_response_decodes(self):
        response = bytes.fromhex(
            "c7 00 1a "
            "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 "
            "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 "
            "0b 00 03 00 03 00 03 00 04 00 03 00 00 04 11 00"
        )
        values = decode_response(response)
        self.assertEqual(len(values), 26)
        self.assertEqual(values[:18], [0] * 18)
        self.assertEqual(values[18:24], [11, 3, 3, 3, 4, 3])
        self.assertEqual(values[24:], [512, 17])

    def test_pulse_frame_matches_chica_server_protocol(self):
        pulses = [1500] * 18
        frame = build_pulse_frame(pulses)
        self.assertEqual(len(frame), 39)
        self.assertEqual(frame[:3], bytes.fromhex("d3 00 12"))
        self.assertEqual(frame[3:5], bytes((1500 & 0x7F, (1500 >> 7) & 0x7F)))

    def test_invalid_response_is_rejected(self):
        with self.assertRaises(ValueError):
            decode_response(bytes.fromhex("d3 00 01 00 00"))
        with self.assertRaises(ValueError):
            decode_response(bytes.fromhex("c7 00 1b 00 00"))

    def test_motion_requires_explicit_relay_command(self):
        project = pathlib.Path(__file__).parents[1] / "firmware" / "hiwonder-usb-host"
        main_source = (project / "main" / "main.cpp").read_text()
        controller_source = (project / "main" / "chica_controller.cpp").read_text()
        self.assertNotIn("setRelay(true)", main_source)
        self.assertIn("torque must be enabled separately", controller_source)
        self.assertIn("setRelay(false)", controller_source)
        self.assertIn("bench mode is active", controller_source)
        self.assertIn("Telemetry stale; torque disabled", controller_source)


if __name__ == "__main__":
    unittest.main()
