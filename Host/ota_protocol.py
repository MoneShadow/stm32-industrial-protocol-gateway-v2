"""OTA 协议工具：CRC、分片帧、ACK/NACK 帧和镜像信息检查。

本文件只做纯协议计算，不访问串口；GUI 和命令行共用。
"""
from __future__ import annotations

import struct
from dataclasses import dataclass

SOF = b"\xAA\x55"
METADATA_QUERY = b"QMETA\r\n"
METADATA_QUERY_PREFIX = "QMETA "
EOT_FRAME = bytes((0xAA, 0x55, 0x04, 0x00, 0x00, 0x00, 0x31, 0x4E))
FRAGMENT_MAX_PAYLOAD = 1024

ACK_TYPE = 0x06
NACK_TYPE = 0x15

NACK_REASONS = {
    0x01: "CRC",
    0x02: "INCOMPLETE",
    0x03: "LENGTH",
    0x04: "FLASH",
    0x05: "STATE",
    0x06: "BUSY",
}

# 与当前 V2 分区布局保持一致，用于基本镜像检查。
MAX_IMAGE_SIZE = 0x60000          # 384 KiB
APP_FLASH_START = 0x08020000
APP_FLASH_END = 0x080E0000
SRAM_START = 0x20000000
SRAM_END = 0x20020000


class ProtocolError(Exception):
    """响应帧格式或 CRC 错误。"""


class ImageValidationError(ValueError):
    """选择的文件不像一个有效的 APP 镜像。"""


@dataclass(frozen=True)
class ResponseFrame:
    frame_type: int
    seq: int
    status: int

    @property
    def is_ack(self) -> bool:
        return self.frame_type == ACK_TYPE and self.status == 0

    @property
    def is_nack(self) -> bool:
        return self.frame_type == NACK_TYPE

    @property
    def reason(self) -> str:
        return NACK_REASONS.get(self.status, f"0x{self.status:02X}")


@dataclass(frozen=True)
class ImageInfo:
    size: int
    crc32: int
    initial_msp: int
    reset_handler: int


@dataclass(frozen=True)
class RunningInfo:
    running_partition: int
    next_run: int
    ota_flag: int
    image_size: int
    image_crc32: int
    firmware_version: int
    metadata_valid: bool


def partition_name(partition: int) -> str:
    """返回分区在界面/日志中的可读名称。"""
    return {
        1: "APP1（A）",
        2: "APP2（B）",
    }.get(partition, "未知")


def _build_crc16_table() -> tuple[int, ...]:
    table = []
    for value in range(256):
        crc = value << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
        table.append(crc)
    return tuple(table)


def _build_crc32_table() -> tuple[int, ...]:
    table = []
    for value in range(256):
        crc = value << 24
        for _ in range(8):
            if crc & 0x80000000:
                crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF
            else:
                crc = (crc << 1) & 0xFFFFFFFF
        table.append(crc)
    return tuple(table)


_CRC16_TABLE = _build_crc16_table()
_CRC32_TABLE = _build_crc32_table()


def crc16(data: bytes) -> int:
    """CRC-16/CCITT-FALSE：poly 0x1021，init 0xFFFF，不反转，xorout 0。"""
    crc = 0xFFFF
    for byte in data:
        crc = ((crc << 8) & 0xFFFF) ^ _CRC16_TABLE[((crc >> 8) ^ byte) & 0xFF]
    return crc


def crc32(data: bytes) -> int:
    """CRC-32/MPEG-2：poly 0x04C11DB7，init 0xFFFFFFFF，不反转，xorout 0。"""
    crc = 0xFFFFFFFF
    for byte in data:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ _CRC32_TABLE[((crc >> 24) ^ byte) & 0xFF]
    return crc ^ 0


def build_fragment_frame(seq: int, payload: bytes) -> bytes:
    if not 0 <= seq <= 0xFFFF:
        raise ValueError("分片序号超出 uint16 范围")
    if len(payload) > FRAGMENT_MAX_PAYLOAD:
        raise ValueError(f"分片长度不能超过 {FRAGMENT_MAX_PAYLOAD}")
    header = struct.pack("<HI", seq, len(payload))
    return header + payload + struct.pack("<H", crc16(payload))


def build_size_frame(image_size: int) -> bytes:
    return struct.pack("<I", image_size)


def build_package_crc_frame(value: int) -> bytes:
    return struct.pack("<I", value)


def build_eot_frame() -> bytes:
    return EOT_FRAME


def build_response_frame(frame_type: int, seq: int, status: int) -> bytes:
    """仅用于测试/模拟设备，生成 8 字节 ACK/NACK 帧。"""
    body = bytes((frame_type,)) + struct.pack("<H", seq) + bytes((status,))
    return SOF + body + struct.pack("<H", crc16(body))


def parse_response_frame(frame: bytes) -> ResponseFrame:
    if len(frame) != 8:
        raise ProtocolError("响应帧长度不是 8 字节")
    if frame[:2] != SOF:
        raise ProtocolError("响应帧头不是 AA 55")
    if crc16(frame[2:6]) != struct.unpack_from("<H", frame, 6)[0]:
        raise ProtocolError("响应帧 CRC16 错误")
    return ResponseFrame(
        frame_type=frame[2],
        seq=struct.unpack_from("<H", frame, 3)[0],
        status=frame[5],
    )


def inspect_image(data: bytes, max_size: int = MAX_IMAGE_SIZE) -> ImageInfo:
    """检查镜像大小、向量表，并计算整包 CRC32。"""
    size = len(data)
    if size < 8:
        raise ImageValidationError("固件文件太小，不足以包含向量表")
    if size > max_size:
        raise ImageValidationError(
            f"固件大小 {size} 超过当前 APP 分区上限 {max_size} 字节")

    initial_msp, reset_handler = struct.unpack_from("<II", data, 0)
    if not SRAM_START <= initial_msp <= SRAM_END:
        raise ImageValidationError(
            f"向量表 MSP 0x{initial_msp:08X} 不在 SRAM 范围内")
    if (reset_handler & 0x01) == 0:
        raise ImageValidationError(
            f"Reset_Handler 0x{reset_handler:08X} 没有 Thumb 位")

    reset_address = reset_handler & ~0x01
    if not APP_FLASH_START <= reset_address < APP_FLASH_END:
        raise ImageValidationError(
            f"Reset_Handler 0x{reset_address:08X} 不在 APP 分区范围内")

    return ImageInfo(
        size=size,
        crc32=crc32(data),
        initial_msp=initial_msp,
        reset_handler=reset_handler,
    )


def parse_running_info_line(line: str) -> RunningInfo:
    """解析 APP 返回的 QMETA 行。"""
    tokens = line.strip().split()
    if not tokens or tokens[0] != "QMETA":
        raise ProtocolError("查询响应不是 QMETA 行")

    fields = {}
    for token in tokens[1:]:
        if "=" not in token:
            raise ProtocolError(f"查询响应字段格式错误: {token}")
        key, value = token.split("=", 1)
        fields[key] = value

    required = (
        "running",
        "next_run",
        "ota_flag",
        "image_size",
        "image_crc32",
        "version",
        "meta_ok",
    )
    missing = [key for key in required if key not in fields]
    if missing:
        raise ProtocolError("查询响应缺少字段: " + ", ".join(missing))

    try:
        running = int(fields["running"], 0)
        next_run = int(fields["next_run"], 0)
        ota_flag = int(fields["ota_flag"], 0)
        image_size = int(fields["image_size"], 0)
        image_crc32 = int(fields["image_crc32"], 0)
        version = int(fields["version"], 0)
        meta_ok = int(fields["meta_ok"], 0)
    except ValueError as exc:
        raise ProtocolError("查询响应字段值无法解析") from exc

    if running not in (0, 1, 2):
        raise ProtocolError(f"查询响应 running 值非法: {running}")
    if meta_ok not in (0, 1):
        raise ProtocolError(f"查询响应 meta_ok 值非法: {meta_ok}")

    return RunningInfo(
        running_partition=running,
        next_run=next_run,
        ota_flag=ota_flag,
        image_size=image_size,
        image_crc32=image_crc32,
        firmware_version=version,
        metadata_valid=bool(meta_ok),
    )
