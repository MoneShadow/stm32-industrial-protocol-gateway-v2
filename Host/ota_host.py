#!/usr/bin/env python3
"""STM32 OTA 上位机：PySide6 (Qt) GUI + 命令行模式。"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

from ota_client import (
    STATUS_ACCEPTED,
    STATUS_FAILED,
    STATUS_UNKNOWN,
    STATUS_VERIFIED,
    OtaUpdater,
    describe_running_info,
    query_running_info,
)
from ota_protocol import ImageValidationError, MAX_IMAGE_SIZE, inspect_image
from serial_transport import SerialTransport, list_serial_ports


def _load_image(path: str, max_size: int):
    image_path = Path(path)
    if not image_path.is_file():
        raise FileNotFoundError(f"固件文件不存在: {path}")
    data = image_path.read_bytes()
    info = inspect_image(data, max_size)
    return image_path, data, info


def _print_image_info(info) -> None:
    print(f"固件大小: {info.size} 字节")
    print(f"整包 CRC32: 0x{info.crc32:08X}")
    print(f"向量表 MSP: 0x{info.initial_msp:08X}")
    print(f"Reset_Handler: 0x{info.reset_handler:08X}")


def _exit_code_for_status(status: str) -> int:
    if status == STATUS_VERIFIED:
        return 0
    if status in (STATUS_ACCEPTED, STATUS_UNKNOWN):
        return 2
    return 1


def run_query_cli(args) -> int:
    """通过串口读取当前运行分区和 metadata，不发送固件。"""
    if not args.port:
        print("查询模式必须指定 --port", file=sys.stderr)
        print("可用串口: " + (", ".join(list_serial_ports()) or "无"), file=sys.stderr)
        return 1

    transport = None
    try:
        transport = SerialTransport(args.port, args.baud)
        info = query_running_info(transport, timeout=args.query_timeout)
    except KeyboardInterrupt:
        print("\n用户中断。")
        return 130
    except Exception as exc:
        print(f"查询失败: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1
    finally:
        if transport is not None:
            transport.close()

    print(f"串口: {args.port} @ {args.baud}")
    print(describe_running_info(info))
    print("查询成功。")
    return 0


def run_cli(args) -> int:
    if not args.port:
        print("命令行模式必须指定 --port", file=sys.stderr)
        print("可用串口: " + (", ".join(list_serial_ports()) or "无"), file=sys.stderr)
        return 2
    if not args.image:
        print("命令行模式必须指定 --image", file=sys.stderr)
        return 2

    try:
        image_path, image, info = _load_image(args.image, args.max_image_size)
    except (OSError, ImageValidationError) as exc:
        print(f"固件检查失败: {exc}", file=sys.stderr)
        return 1

    print(f"固件: {image_path}")
    _print_image_info(info)
    print(f"串口: {args.port} @ {args.baud}")

    last_bucket = [-1]

    def progress(done: int, total: int) -> None:
        if total <= 0:
            return
        percent = int(done * 100 / total)
        bucket = percent // 10
        if bucket != last_bucket[0]:
            print(f"[进度] {percent:3d}% ({done}/{total} 字节)", flush=True)
            last_bucket[0] = bucket

    def log(message: str) -> None:
        print(message, flush=True)

    transport = None
    try:
        transport = SerialTransport(args.port, args.baud)
        updater = OtaUpdater(
            transport,
            start_timeout=args.start_timeout,
            erase_timeout=args.erase_timeout,
            fragment_timeout=args.fragment_timeout,
            finish_timeout=args.finish_timeout,
            max_image_size=args.max_image_size,
            log_cb=log,
            progress_cb=progress,
        )
        result = updater.update(image)
        print()
        print(f"结果: {result.message}")
        if result.status == STATUS_VERIFIED:
            print("升级成功。")
        elif result.status == STATUS_FAILED:
            print("升级失败。")
        else:
            print("升级完成状态未完全确认，请查看上面的设备日志。")
        return _exit_code_for_status(result.status)
    except KeyboardInterrupt:
        print("\n用户中断。设备如果已收到部分数据，可能需要复位后再试。")
        return 130
    except Exception as exc:
        print(f"升级失败: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1
    finally:
        if transport is not None:
            transport.close()


def run_gui(initial_port: str | None, initial_image: str | None,
            initial_baud: str = "115200") -> int:
    try:
        from ota_host_qt import run_gui as run_qt_gui
    except Exception as exc:
        print(f"GUI 启动失败（需要 PySide6）: {exc}", file=sys.stderr)
        print("请安装: pip install PySide6", file=sys.stderr)
        print("或使用命令行模式: python3 ota_host.py --cli --port ... --image ...",
              file=sys.stderr)
        return 1
    return run_qt_gui(initial_port, initial_image, initial_baud)


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="STM32 OTA 上位机（AA55 / 分片 CRC16 / 整包 CRC32 / EOT）")
    parser.add_argument("--cli", action="store_true",
                        help="命令行模式；不指定则启动 GUI")
    parser.add_argument("--query", action="store_true",
                        help="查询当前运行分区和 metadata 后退出，不需要 --image；隐含命令行模式")
    parser.add_argument("--port", help="串口设备，例如 /dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=115200, help="波特率")
    parser.add_argument("--image", help="固件 .bin 文件路径")
    parser.add_argument("--query-timeout", type=float, default=1.0,
                        help="查询当前运行分区的超时秒数（默认 1.0）")
    parser.add_argument("--max-image-size", type=lambda x: int(x, 0),
                        default=MAX_IMAGE_SIZE, help="允许的最大固件字节数")
    parser.add_argument("--start-timeout", type=float, default=3.0)
    parser.add_argument("--erase-timeout", type=float, default=60.0)
    parser.add_argument("--fragment-timeout", type=float, default=5.0)
    parser.add_argument("--finish-timeout", type=float, default=15.0)
    return parser


def main() -> int:
    parser = build_arg_parser()
    args = parser.parse_args()

    if args.query:
        if args.image:
            print("--query 模式不能同时指定 --image", file=sys.stderr)
            return 1
        return run_query_cli(args)

    if args.cli:
        return run_cli(args)

    try:
        return run_gui(args.port, args.image, str(args.baud))
    except Exception as exc:
        print(f"GUI 启动失败: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
