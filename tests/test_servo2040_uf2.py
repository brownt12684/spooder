import pathlib
import struct
import unittest


BLOCK_SIZE = 512
MAXIMUM_SIZE = 2 * 1024 * 1024
MAGIC_START_0 = 0x0A324655
MAGIC_START_1 = 0x9E5D5157
MAGIC_END = 0x0AB16F30
FAMILY_ID_PRESENT = 0x00002000
RP2040_FAMILY_ID = 0xE48BFF56
RP2040_FLASH_START = 0x10000000
RP2040_FLASH_END = 0x10200000


def validate_uf2(data):
    if not data or len(data) > MAXIMUM_SIZE or len(data) % BLOCK_SIZE:
        return False
    expected_blocks = len(data) // BLOCK_SIZE
    for index in range(expected_blocks):
        block = data[index * BLOCK_SIZE:(index + 1) * BLOCK_SIZE]
        start_0, start_1, flags, target, payload_size, block_number, total_blocks, family_id = struct.unpack_from("<8I", block)
        end_magic = struct.unpack_from("<I", block, 508)[0]
        if start_0 != MAGIC_START_0 or start_1 != MAGIC_START_1 or end_magic != MAGIC_END:
            return False
        if not flags & FAMILY_ID_PRESENT or family_id != RP2040_FAMILY_ID:
            return False
        if target < RP2040_FLASH_START or target + payload_size > RP2040_FLASH_END:
            return False
        if not 0 < payload_size <= 476 or block_number != index or total_blocks != expected_blocks:
            return False
    return True


class Servo2040Uf2Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.path = pathlib.Path(__file__).parents[1] / "firmware" / "servo2040-safety" / "original-chica-servo2040-v0.0.1.uf2"
        cls.official = cls.path.read_bytes()

    def test_official_original_uf2_is_valid(self):
        self.assertTrue(validate_uf2(self.official))

    def test_truncated_file_is_rejected(self):
        self.assertFalse(validate_uf2(self.official[:-1]))

    def test_wrong_magic_is_rejected(self):
        broken = bytearray(self.official)
        struct.pack_into("<I", broken, 0, 0)
        self.assertFalse(validate_uf2(broken))

    def test_wrong_block_number_is_rejected(self):
        broken = bytearray(self.official)
        struct.pack_into("<I", broken, 20, 1)
        self.assertFalse(validate_uf2(broken))

    def test_wrong_total_count_is_rejected(self):
        broken = bytearray(self.official)
        struct.pack_into("<I", broken, 24, 1)
        self.assertFalse(validate_uf2(broken))

    def test_oversized_image_is_rejected(self):
        self.assertFalse(validate_uf2(bytes(MAXIMUM_SIZE + BLOCK_SIZE)))


if __name__ == "__main__":
    unittest.main()
