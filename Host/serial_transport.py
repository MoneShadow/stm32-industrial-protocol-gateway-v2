"""串口传输层。

Linux 下不依赖 pyserial，直接使用 termios；如果安装了 pyserial，
则优先使用 pyserial（Windows 下必须安装 pyserial）。
"""
from __future__ import annotations

import glob
import os
import time
from typing import List

try:  # pyserial 是可选的
    import serial as _pyserial
    from serial.tools import list_ports as _pyserial_ports
except Exception:  # ImportError 或驱动相关问题
    _pyserial = None
    _pyserial_ports = None


class SerialTransportError(Exception):
    """串口打开、读写失败。"""


def list_serial_ports() -> List[str]:
    """返回当前可见的串口设备路径。"""
    if _pyserial_ports is not None:
        try:
            return sorted({port.device for port in _pyserial_ports.comports()})
        except Exception:
            pass

    patterns = (
        "/dev/ttyACM*",
        "/dev/ttyUSB*",
        "/dev/ttyCH343USB*",
        "/dev/serial/by-id/*",
    )
    found = set()
    for pattern in patterns:
        found.update(glob.glob(pattern))
    return sorted(found)


class SerialTransport:
    """统一的串口读写接口。"""

    def __init__(self, port: str, baud: int = 115200):
        self.port = port
        self.baud = baud
        self._serial = None
        self._fd = None

        if _pyserial is not None:
            try:
                self._serial = _pyserial.Serial(
                    port=port,
                    baudrate=baud,
                    timeout=0,
                    write_timeout=1.0,
                )
            except Exception as exc:
                raise SerialTransportError(f"打开串口 {port} 失败: {exc}") from exc
            return

        if os.name != "posix":
            raise SerialTransportError(
                "当前系统没有 pyserial；Windows 下请先执行 pip install pyserial")

        try:
            import termios
            self._fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
            attrs = termios.tcgetattr(self._fd)
            attrs[0] &= ~(
                termios.IGNBRK | termios.BRKINT | termios.PARMRK |
                termios.ISTRIP | termios.INLCR | termios.IGNCR |
                termios.ICRNL | termios.IXON
            )
            attrs[1] &= ~termios.OPOST
            attrs[2] &= ~(termios.CSIZE | termios.PARENB | termios.CSTOPB)
            attrs[2] |= termios.CS8 | termios.CREAD | termios.CLOCAL
            attrs[3] &= ~(
                termios.ECHO | termios.ECHONL | termios.ICANON |
                termios.ISIG | termios.IEXTEN
            )
            speed = getattr(termios, f"B{baud}", None)
            if speed is None:
                raise SerialTransportError(f"不支持的波特率: {baud}")
            attrs[4] = speed
            attrs[5] = speed
            attrs[6][termios.VMIN] = 0
            attrs[6][termios.VTIME] = 0
            termios.tcsetattr(self._fd, termios.TCSANOW, attrs)
            termios.tcflush(self._fd, termios.TCIOFLUSH)
        except SerialTransportError:
            self.close()
            raise
        except Exception as exc:
            self.close()
            raise SerialTransportError(f"打开串口 {port} 失败: {exc}") from exc

    def close(self) -> None:
        if self._serial is not None:
            try:
                self._serial.close()
            except Exception:
                pass
            self._serial = None
        if self._fd is not None:
            try:
                os.close(self._fd)
            except OSError:
                pass
            self._fd = None

    def write(self, data: bytes) -> None:
        if self._serial is not None:
            try:
                self._serial.write(data)
                self._serial.flush()
            except Exception as exc:
                raise SerialTransportError(f"串口写入失败: {exc}") from exc
            return

        if self._fd is None:
            raise SerialTransportError("串口未打开")
        view = memoryview(data)
        while view:
            try:
                written = os.write(self._fd, view)
                view = view[written:]
            except BlockingIOError:
                time.sleep(0.001)
            except OSError as exc:
                raise SerialTransportError(f"串口写入失败: {exc}") from exc

    def read_available(self) -> bytes:
        if self._serial is not None:
            try:
                waiting = self._serial.in_waiting
                if waiting:
                    return self._serial.read(waiting)
                return self._serial.read(1)
            except Exception as exc:
                raise SerialTransportError(f"串口读取失败: {exc}") from exc

        if self._fd is None:
            raise SerialTransportError("串口未打开")
        try:
            return os.read(self._fd, 4096)
        except BlockingIOError:
            return b""
        except OSError as exc:
            raise SerialTransportError(f"串口读取失败: {exc}") from exc

    def wait_readable(self, timeout: float) -> None:
        """等待最多 timeout 秒，有数据或超时后返回。"""
        if self._serial is not None:
            if os.name == "posix":
                try:
                    import select
                    select.select([self._serial.fileno()], [], [], max(0.0, timeout))
                    return
                except Exception:
                    pass
            time.sleep(min(max(0.0, timeout), 0.01))
            return

        if self._fd is None:
            raise SerialTransportError("串口未打开")
        try:
            import select
            select.select([self._fd], [], [], max(0.0, timeout))
        except OSError:
            pass

    def flush_input(self) -> None:
        if self._serial is not None:
            try:
                self._serial.reset_input_buffer()
            except Exception:
                pass
            return

        if self._fd is None:
            return
        try:
            import termios
            termios.tcflush(self._fd, termios.TCIOFLUSH)
        except OSError:
            pass
