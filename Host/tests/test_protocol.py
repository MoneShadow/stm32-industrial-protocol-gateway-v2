import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import ota_protocol as proto


class ProtocolTest(unittest.TestCase):
    def test_crc_known_values(self):
        self.assertEqual(proto.crc16(b"123456789"), 0x29B1)
        self.assertEqual(proto.crc32(b"123456789"), 0x0376E6E7)

    def test_eot_frame_is_fixed(self):
        self.assertEqual(proto.EOT_FRAME,
                         bytes((0xAA, 0x55, 0x04, 0x00, 0x00, 0x00, 0x31, 0x4E)))

    def test_fragment_frame_layout(self):
        payload = b"abcde"
        frame = proto.build_fragment_frame(0x1234, payload)
        self.assertEqual(frame[:2], b"\x34\x12")
        self.assertEqual(struct.unpack_from("<I", frame, 2)[0], len(payload))
        self.assertEqual(frame[6:6 + len(payload)], payload)
        self.assertEqual(struct.unpack_from("<H", frame, 6 + len(payload))[0],
                         proto.crc16(payload))

    def test_response_round_trip(self):
        frame = proto.build_response_frame(proto.ACK_TYPE, 0x1234, 0)
        response = proto.parse_response_frame(frame)
        self.assertTrue(response.is_ack)
        self.assertFalse(response.is_nack)
        self.assertEqual(response.seq, 0x1234)

        frame = proto.build_response_frame(proto.NACK_TYPE, 7, 0x01)
        response = proto.parse_response_frame(frame)
        self.assertTrue(response.is_nack)
        self.assertEqual(response.seq, 7)
        self.assertEqual(response.reason, "CRC")

    def test_bad_response_crc(self):
        frame = bytearray(proto.build_response_frame(proto.ACK_TYPE, 1, 0))
        frame[-1] ^= 0x01
        with self.assertRaises(proto.ProtocolError):
            proto.parse_response_frame(bytes(frame))

    def test_inspect_image(self):
        data = struct.pack("<II", 0x20020000, 0x08023645) + b"\x00" * 100
        info = proto.inspect_image(data)
        self.assertEqual(info.size, len(data))
        self.assertEqual(info.crc32, proto.crc32(data))
        self.assertEqual(info.initial_msp, 0x20020000)
        self.assertEqual(info.reset_handler, 0x08023645)

    def test_inspect_image_rejects_bad_vector(self):
        with self.assertRaises(proto.ImageValidationError):
            proto.inspect_image(b"short")
        with self.assertRaises(proto.ImageValidationError):
            proto.inspect_image(struct.pack("<II", 0x10000000, 0x08023645))
        with self.assertRaises(proto.ImageValidationError):
            proto.inspect_image(struct.pack("<II", 0x20020000, 0x08023644))
        with self.assertRaises(proto.ImageValidationError):
            proto.inspect_image(struct.pack("<II", 0x20020000, 0x08010001))


if __name__ == "__main__":
    unittest.main()
