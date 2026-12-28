"""OTA 升级客户端状态机。"""
from __future__ import annotations

import time
from collections import deque
from dataclasses import dataclass
from typing import Callable, List, Optional

import ota_protocol as proto


class OtaError(Exception):
    """OTA 流程失败。"""


class OtaTimeoutError(OtaError):
    """等待设备响应超时。"""


STATUS_VERIFIED = "verified"
STATUS_ACCEPTED = "accepted"
STATUS_FAILED = "failed"
STATUS_UNKNOWN = "unknown"

FAILURE_MARKERS = (
    "crc32_error",
    "upgrade failed",
    "rollback",
    "image_size invalid",
    "target flash erase failed",
    "target flash write failed",
    "external flash read failed",
    "target APP vector invalid",
    "metadata next_run invalid",
    "metadata read failed",
    "no valid APP",
    "no new firmware",
    "OTA metadata write failed",
)


@dataclass
class OtaResult:
    status: str
    message: str
    device_text: str


class OtaUpdater:
    """通过一个串口传输对象完成整套升级流程。"""

    def __init__(
        self,
        transport,
        *,
        start_timeout: float = 3.0,
        erase_timeout: float = 60.0,
        fragment_timeout: float = 5.0,
        finish_timeout: float = 15.0,
        fragment_crc_retries: int = 3,
        start_delay: float = 0.3,
        max_image_size: int = proto.MAX_IMAGE_SIZE,
        log_cb: Optional[Callable[[str], None]] = None,
        progress_cb: Optional[Callable[[int, int], None]] = None,
    ):
        self.transport = transport
        self.start_timeout = start_timeout
        self.erase_timeout = erase_timeout
        self.fragment_timeout = fragment_timeout
        self.finish_timeout = finish_timeout
        self.fragment_crc_retries = fragment_crc_retries
        self.start_delay = start_delay
        self.max_image_size = max_image_size
        self._log_cb = log_cb
        self._progress_cb = progress_cb

        self._rx = bytearray()
        self._frames = deque()
        self._text_pending = bytearray()
        self._device_bytes = bytearray()
        self._post_nacks: List[proto.ResponseFrame] = []

    # ------------------------------------------------------------------
    # 日志/进度
    # ------------------------------------------------------------------
    def _log(self, message: str) -> None:
        if self._log_cb is not None:
            self._log_cb(message)

    def _log_device_line(self, line: str) -> None:
        if self._log_cb is not None:
            self._log_cb(f"[设备] {line}")

    def _progress(self, done: int, total: int) -> None:
        if self._progress_cb is not None:
            self._progress_cb(done, total)

    # ------------------------------------------------------------------
    # 串口接收解析
    # ------------------------------------------------------------------
    def _pump(self, timeout: float) -> None:
        self.transport.wait_readable(timeout)
        data = self.transport.read_available()
        if data:
            self._rx.extend(data)

    def _emit_text_bytes(self, data: bytes) -> None:
        if not data:
            return
        self._device_bytes.extend(data)
        self._text_pending.extend(data)
        while True:
            index = self._text_pending.find(b"\n")
            if index < 0:
                break
            line = bytes(self._text_pending[:index]).rstrip(b"\r")
            del self._text_pending[:index + 1]
            self._log_device_line(line.decode("utf-8", "replace"))

    def _flush_text_line(self) -> None:
        if self._text_pending:
            line = bytes(self._text_pending).rstrip(b"\r")
            self._text_pending.clear()
            self._log_device_line(line.decode("utf-8", "replace"))

    def _consume_rx(self) -> None:
        while True:
            index = self._rx.find(proto.SOF)
            if index < 0:
                if len(self._rx) > 1:
                    self._emit_text_bytes(bytes(self._rx[:-1]))
                    del self._rx[:-1]
                break
            if index > 0:
                self._emit_text_bytes(bytes(self._rx[:index]))
                del self._rx[:index]
            if len(self._rx) < 8:
                break
            frame = bytes(self._rx[:8])
            try:
                response = proto.parse_response_frame(frame)
            except proto.ProtocolError:
                # 可能是设备日志里恰好出现了 AA 55，丢弃两个字节继续找
                del self._rx[:2]
                continue
            del self._rx[:8]
            self._frames.append(response)

    def _wait_frame(self, timeout: float, what: str) -> proto.ResponseFrame:
        deadline = time.monotonic() + timeout
        while True:
            if self._frames:
                return self._frames.popleft()
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise OtaTimeoutError(f"等待{what}响应超时")
            self._pump(min(0.05, remaining))
            self._consume_rx()

    def _expect_ack(self, seq: int, timeout: float, what: str) -> None:
        response = self._wait_frame(timeout, what)
        if response.is_ack and response.seq == seq:
            self._log(f"收到{what} ACK seq={seq}")
            return
        if response.is_nack:
            raise OtaError(
                f"{what} 收到 NACK seq={response.seq} "
                f"reason={response.reason}")
        raise OtaError(
            f"{what} 收到不符合预期的响应: type=0x{response.frame_type:02X} "
            f"seq={response.seq} status=0x{response.status:02X}")

    # ------------------------------------------------------------------
    # 协议步骤
    # ------------------------------------------------------------------
    def _send_one_fragment(self, seq: int, payload: bytes) -> None:
        attempts = 0
        while True:
            self.transport.write(proto.build_fragment_frame(seq, payload))
            try:
                response = self._wait_frame(self.fragment_timeout,
                                            f"分片 {seq} 的 ACK")
            except OtaTimeoutError as exc:
                raise OtaError(
                    f"分片 {seq} 等待 ACK 超时；设备可能仍在处理或需要复位") from exc

            if response.is_ack and response.seq == seq:
                return
            if response.is_nack:
                if response.seq != seq:
                    raise OtaError(
                        f"分片 {seq} 收到其它序号的 NACK: seq={response.seq} "
                        f"reason={response.reason}")
                if response.status == 0x01 and attempts < self.fragment_crc_retries:
                    attempts += 1
                    self._log(
                        f"分片 {seq} 收到 CRC NACK，重发 "
                        f"({attempts}/{self.fragment_crc_retries})")
                    continue
                raise OtaError(
                    f"分片 {seq} 被 NACK，reason={response.reason}")
            raise OtaError(
                f"分片 {seq} 收到异常响应: type=0x{response.frame_type:02X} "
                f"seq={response.seq} status=0x{response.status:02X}")

    def _finish(self) -> OtaResult:
        self._log("固件发送完成，等待设备重启/搬运日志...")
        deadline = time.monotonic() + self.finish_timeout
        drained = False

        while True:
            while self._frames:
                response = self._frames.popleft()
                if response.is_nack:
                    self._post_nacks.append(response)
                    self._log(
                        f"设备返回 NACK seq={response.seq} "
                        f"reason={response.reason}")
                else:
                    self._log(
                        f"设备返回响应 type=0x{response.frame_type:02X} "
                        f"seq={response.seq} status=0x{response.status:02X}")

            text = bytes(self._device_bytes)
            if (b"crc32_OK" in text or self._post_nacks or
                    any(marker.encode() in text for marker in FAILURE_MARKERS)):
                if not drained:
                    # 再收一小段，避免漏掉紧跟着的日志，例如 bootloader 的 crc32_OK
                    self._pump(0.2)
                    self._consume_rx()
                    drained = True
                    continue
                break

            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            self._pump(min(0.05, remaining))
            self._consume_rx()

        # 收尾：处理剩余帧，把残留文本吐出
        self._pump(0.05)
        self._consume_rx()
        while self._frames:
            response = self._frames.popleft()
            if response.is_nack:
                self._post_nacks.append(response)
                self._log(
                    f"设备返回 NACK seq={response.seq} "
                    f"reason={response.reason}")
        if self._rx:
            self._emit_text_bytes(bytes(self._rx))
            self._rx.clear()
        self._flush_text_line()

        text = bytes(self._device_bytes).decode("utf-8", "replace")
        if "crc32_OK" in text:
            message = "升级完成：设备已通过 bootloader CRC32 校验并跳转新 APP"
            if "metadata write failed" in text:
                message += "；但设备报告 metadata 写入失败，重启后可能需要重试"
            return OtaResult(STATUS_VERIFIED, message, text)

        failure_markers = [marker for marker in FAILURE_MARKERS if marker in text]
        if self._post_nacks:
            reasons = ", ".join(response.reason for response in self._post_nacks)
            return OtaResult(
                STATUS_FAILED,
                f"设备返回 NACK: {reasons}（升级未完成）",
                text,
            )
        if failure_markers:
            return OtaResult(
                STATUS_FAILED,
                "设备报告升级失败: " + ", ".join(failure_markers),
                text,
            )
        if "OTA update success" in text:
            return OtaResult(
                STATUS_ACCEPTED,
                "设备已接收并准备重启，但未捕获到 bootloader 的 crc32_OK 日志；"
                "实际是否完成请结合设备日志或复位后状态确认",
                text,
            )
        return OtaResult(
            STATUS_UNKNOWN,
            "协议发送完成，但未捕获到可识别的设备完成/失败日志",
            text,
        )

    def update(self, image: bytes) -> OtaResult:
        if not image:
            raise OtaError("固件内容为空")
        if len(image) > self.max_image_size:
            raise OtaError(
                f"固件大小 {len(image)} 超过上限 {self.max_image_size}")

        self._rx.clear()
        self._frames.clear()
        self._text_pending.clear()
        self._device_bytes.clear()
        self._post_nacks.clear()

        if self.start_delay > 0:
            time.sleep(self.start_delay)
        self.transport.flush_input()

        total = len(image)
        self._progress(0, total)
        self._log("发送帧开始标志 AA 55")
        self.transport.write(proto.SOF)
        self._expect_ack(0, self.start_timeout, "帧开始")

        self._log(f"发送固件大小 {total} 字节，等待设备预擦除")
        self.transport.write(proto.build_size_frame(total))
        self._expect_ack(0, self.erase_timeout, "固件大小/预擦除")

        seq = 0
        offset = 0
        while offset < total:
            payload = image[offset:offset + proto.FRAGMENT_MAX_PAYLOAD]
            self._send_one_fragment(seq, payload)
            offset += len(payload)
            seq += 1
            self._progress(offset, total)

        self._log(f"{seq} 个分片全部 ACK，发送整包 CRC32 和 EOT")
        self.transport.write(proto.build_package_crc_frame(proto.crc32(image)))
        time.sleep(0.05)
        self.transport.write(proto.EOT_FRAME)

        return self._finish()


def describe_running_info(info: proto.RunningInfo) -> str:
    """把设备返回的运行分区/metadata 格式化成界面和 CLI 可读文本。"""
    lines = []
    if info.running_partition in (1, 2):
        lines.append(f"当前运行分区：{proto.partition_name(info.running_partition)}")
        target = 3 - info.running_partition
        lines.append(f"建议发送的 OTA 镜像：{proto.partition_name(target)} 固件")
    else:
        lines.append("当前运行分区：未知")

    if info.metadata_valid:
        next_run = proto.partition_name(info.next_run)
        if info.next_run not in (1, 2):
            next_run = f"未知（{info.next_run}）"
        lines.append(
            "metadata："
            f"image_size={info.image_size} "
            f"image_crc32=0x{info.image_crc32:08X} "
            f"version={info.firmware_version} "
            f"OTA_Flag={info.ota_flag} "
            f"next_run={next_run}")
        if info.ota_flag == 1:
            lines.append(
                "注意：设备存在待升级标志 OTA_Flag=1，请先完成当前升级。")
    else:
        lines.append("metadata：读取失败")

    return "\n".join(lines)


def query_running_info(transport, *, timeout: float = 1.0,
                       cancel_event=None) -> proto.RunningInfo:
    """向当前运行的 APP 查询运行分区和 metadata。"""
    if cancel_event is not None and cancel_event.is_set():
        raise OtaError("分区查询已取消")

    transport.flush_input()
    transport.write(proto.METADATA_QUERY)

    deadline = time.monotonic() + timeout
    buf = bytearray()

    while True:
        if cancel_event is not None and cancel_event.is_set():
            raise OtaError("分区查询已取消")

        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise OtaTimeoutError("等待当前运行分区查询响应超时")

        transport.wait_readable(min(0.05, remaining))
        data = transport.read_available()
        if not data:
            continue

        buf.extend(data)
        while True:
            index = buf.find(b"\n")
            if index < 0:
                break
            raw = bytes(buf[:index]).rstrip(b"\r")
            del buf[:index + 1]
            line = raw.decode("utf-8", "replace")
            pos = line.find(proto.METADATA_QUERY_PREFIX)
            if pos >= 0:
                try:
                    return proto.parse_running_info_line(line[pos:])
                except proto.ProtocolError as exc:
                    raise OtaError(f"分区查询响应解析失败: {exc}") from exc
