import struct
import sys
import threading
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import ota_client as client
import ota_protocol as proto


class FakeDeviceTransport:
    """最小设备模拟：按当前主机的协议产生 ACK/NACK 和完成日志。"""

    def __init__(self, image, *, nack_first_fragment=False, accepted_only=False):
        self.image = image
        self.nack_first_fragment = nack_first_fragment
        self.accepted_only = accepted_only
        self.buf = bytearray()
        self.tx = bytearray()
        self.state = "start"
        self.remaining = 0
        self.did_nack = False
        self.received_payload = bytearray()

    def wait_readable(self, timeout):
        return None

    def read_available(self):
        data = bytes(self.tx)
        self.tx.clear()
        return data

    def flush_input(self):
        self.buf.clear()
        self.tx.clear()

    def write(self, data):
        self.buf.extend(data)
        self._process()

    def _process(self):
        while True:
            if self.state == "start":
                if len(self.buf) < 2:
                    return
                assert bytes(self.buf[:2]) == proto.SOF
                del self.buf[:2]
                self.tx.extend(proto.build_response_frame(proto.ACK_TYPE, 0, 0))
                self.state = "size"
            elif self.state == "size":
                if len(self.buf) < 4:
                    return
                self.remaining = struct.unpack_from("<I", self.buf, 0)[0]
                del self.buf[:4]
                self.tx.extend(proto.build_response_frame(proto.ACK_TYPE, 0, 0))
                self.state = "frag"
            elif self.state == "frag":
                if len(self.buf) < 6:
                    return
                seq, length = struct.unpack_from("<HI", self.buf, 0)
                frame_len = 6 + length + 2
                if len(self.buf) < frame_len:
                    return
                frame = bytes(self.buf[:frame_len])
                del self.buf[:frame_len]
                payload = frame[6:6 + length]
                if struct.unpack_from("<H", frame, 6 + length)[0] != proto.crc16(payload):
                    self.tx.extend(proto.build_response_frame(proto.NACK_TYPE, seq, 1))
                    continue
                if self.nack_first_fragment and not self.did_nack:
                    self.did_nack = True
                    self.tx.extend(proto.build_response_frame(proto.NACK_TYPE, seq, 1))
                    continue
                self.received_payload.extend(payload)
                self.tx.extend(proto.build_response_frame(proto.ACK_TYPE, seq, 0))
                self.remaining -= length
                if self.remaining == 0:
                    self.state = "crc"
            elif self.state == "crc":
                if len(self.buf) < 4:
                    return
                package_crc = struct.unpack_from("<I", self.buf, 0)[0]
                del self.buf[:4]
                if package_crc != proto.crc32(self.image):
                    self.tx.extend(proto.build_response_frame(proto.NACK_TYPE, 0, 1))
                self.state = "eot"
            elif self.state == "eot":
                if len(self.buf) < 8:
                    return
                frame = bytes(self.buf[:8])
                del self.buf[:8]
                assert frame == proto.EOT_FRAME
                if self.accepted_only:
                    self.tx.extend(b"OTA update success, rebooting...\r\n")
                else:
                    self.tx.extend(
                        b"OTA update success, rebooting...\r\ncrc32_OK\r\n")
                self.state = "done"
            else:
                return


class FakeQueryTransport:
    """按分块返回查询响应的最小串口模拟。"""

    def __init__(self, chunks):
        self.chunks = list(chunks)
        self.tx = bytearray()
        self.flushed = 0

    def wait_readable(self, timeout):
        return None

    def read_available(self):
        if not self.chunks:
            return b""
        return self.chunks.pop(0)

    def flush_input(self):
        self.flushed += 1

    def write(self, data):
        self.tx.extend(data)


class CancellingQueryTransport(FakeQueryTransport):
    def __init__(self, cancel_event):
        super().__init__([])
        self.cancel_event = cancel_event

    def wait_readable(self, timeout):
        self.cancel_event.set()


QUERY_LINE = (
    "QMETA running=2 next_run=2 ota_flag=0 image_size=155800 "
    "image_crc32=0xFA509736 version=0 meta_ok=1\r\n")


class ClientTest(unittest.TestCase):
    def test_success(self):
        image = bytes((i * 7) & 0xFF for i in range(2500))
        device = FakeDeviceTransport(image)
        updater = client.OtaUpdater(
            device, start_delay=0, finish_timeout=1.0)
        result = updater.update(image)
        self.assertEqual(result.status, client.STATUS_VERIFIED)
        self.assertEqual(bytes(device.received_payload), image)

    def test_fragment_crc_nack_retry(self):
        image = bytes((i * 11) & 0xFF for i in range(1100))
        device = FakeDeviceTransport(image, nack_first_fragment=True)
        updater = client.OtaUpdater(
            device, start_delay=0, finish_timeout=1.0)
        result = updater.update(image)
        self.assertEqual(result.status, client.STATUS_VERIFIED)
        self.assertTrue(device.did_nack)
        self.assertEqual(bytes(device.received_payload), image)

    def test_accepted_without_bootloader_log(self):
        image = bytes((i * 3) & 0xFF for i in range(1100))
        device = FakeDeviceTransport(image, accepted_only=True)
        updater = client.OtaUpdater(
            device, start_delay=0, finish_timeout=0.4)
        result = updater.update(image)
        self.assertEqual(result.status, client.STATUS_ACCEPTED)

    def test_query_running_info(self):
        transport = FakeQueryTransport([
            b"booting\r\n",
            b"QMETA running=2 next_run=2 ota_flag=0 image_size=155800 ",
            b"image_crc32=0xFA509736 version=0 meta_ok=1\r\n",
        ])
        info = client.query_running_info(transport, timeout=0.2)
        self.assertEqual(transport.tx, proto.METADATA_QUERY)
        self.assertEqual(transport.flushed, 1)
        self.assertEqual(info.running_partition, 2)
        self.assertTrue(info.metadata_valid)
        description = client.describe_running_info(info)
        self.assertIn("当前运行分区：APP2（B）", description)
        self.assertIn("建议发送的 OTA 镜像：APP1（A）", description)
        self.assertIn("OTA_Flag=0", description)

    def test_query_running_info_times_out(self):
        transport = FakeQueryTransport([])
        with self.assertRaises(client.OtaTimeoutError):
            client.query_running_info(transport, timeout=0.02)

    def test_query_running_info_can_be_cancelled(self):
        cancel_event = threading.Event()
        transport = CancellingQueryTransport(cancel_event)
        with self.assertRaises(client.OtaError):
            client.query_running_info(
                transport, timeout=1.0, cancel_event=cancel_event)
        self.assertTrue(cancel_event.is_set())

    def test_query_running_info_rejects_bad_response(self):
        transport = FakeQueryTransport([QUERY_LINE.replace("running=2", "running=9").encode()])
        with self.assertRaises(client.OtaError):
            client.query_running_info(transport, timeout=0.2)

    def test_describe_invalid_metadata(self):
        info = proto.parse_running_info_line(
            "QMETA running=2 next_run=0 ota_flag=0 image_size=0 "
            "image_crc32=0x0 version=0 meta_ok=0")
        description = client.describe_running_info(info)
        self.assertIn("建议发送的 OTA 镜像：APP1（A）", description)
        self.assertIn("metadata：读取失败", description)


if __name__ == "__main__":
    unittest.main()
