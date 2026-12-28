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

    def test_parse_running_info_line(self):
        info = proto.parse_running_info_line(
            "QMETA running=2 next_run=2 ota_flag=0 image_size=155800 "
            "image_crc32=0xFA509736 version=0 meta_ok=1")
        self.assertEqual(info.running_partition, 2)
        self.assertEqual(info.next_run, 2)
        self.assertEqual(info.ota_flag, 0)
        self.assertEqual(info.image_size, 155800)
        self.assertEqual(info.image_crc32, 0xFA509736)
        self.assertEqual(info.firmware_version, 0)
        self.assertTrue(info.metadata_valid)

    def test_parse_running_info_rejects_bad_line(self):
        base = ("QMETA running=1 next_run=2 ota_flag=0 image_size=10 "
                "image_crc32=0x1234 version=0 meta_ok=1")
        bad_lines = (
            base.replace("QMETA ", "OTHER "),
            base.replace(" meta_ok=1", ""),
            base.replace("running=1", "running=3"),
            base.replace("meta_ok=1", "meta_ok=2"),
            base.replace("image_size=10", "image_size=oops"),
            base + " bare",
        )
        for line in bad_lines:
            with self.subTest(line=line):
                with self.assertRaises(proto.ProtocolError):
                    proto.parse_running_info_line(line)

    def test_running_partition_name(self):
        self.assertEqual(proto.partition_name(1), "APP1（A）")
        self.assertEqual(proto.partition_name(2), "APP2（B）")
        self.assertEqual(proto.partition_name(0), "未知")


if __name__ == "__main__":
    unittest.main()
