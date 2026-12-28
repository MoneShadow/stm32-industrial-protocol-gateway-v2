"""PySide6 图形界面上位机。"""
from __future__ import annotations

import sys
import threading
import time
from pathlib import Path

from PySide6.QtCore import QThread, QTimer, Signal
from PySide6.QtGui import QFont
from PySide6.QtWidgets import (
    QApplication,
    QComboBox,
    QFileDialog,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMainWindow,
    QMessageBox,
    QPlainTextEdit,
    QProgressBar,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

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


def _load_image(path: str):
    image_path = Path(path)
    if not image_path.is_file():
        raise FileNotFoundError(f"固件文件不存在: {path}")
    data = image_path.read_bytes()
    return image_path, data, inspect_image(data, MAX_IMAGE_SIZE)


class OtaWorker(QThread):
    log = Signal(str)
    progress = Signal(int, int)
    done = Signal(object)
    failed = Signal(str)

    def __init__(self, port: str, baud: int, image: bytes):
        super().__init__()
        self.port = port
        self.baud = baud
        self.image = image

    def run(self) -> None:
        transport = None
        result = None
        error_text = None
        try:
            self.log.emit(f"打开串口 {self.port} ...")
            transport = SerialTransport(self.port, self.baud)
            updater = OtaUpdater(
                transport,
                log_cb=lambda message: self.log.emit(message),
                progress_cb=lambda done, total: self.progress.emit(done, total),
            )
            result = updater.update(self.image)
        except Exception as exc:
            error_text = f"{type(exc).__name__}: {exc}"
        finally:
            if transport is not None:
                transport.close()

        if error_text is not None:
            self.failed.emit(error_text)
        elif result is not None:
            self.done.emit(result)


class OtaQueryWorker(QThread):
    """只读查询当前运行分区；可被 OTA 开始操作取消。"""

    done = Signal(object)
    failed = Signal(str)
    cancelled = Signal()

    def __init__(self, port: str, baud: int, timeout: float = 1.0):
        super().__init__()
        self.port = port
        self.baud = baud
        self.timeout = timeout
        self._cancel_event = threading.Event()

    def cancel(self) -> None:
        self._cancel_event.set()

    def run(self) -> None:
        transport = None
        info = None
        error_text = None
        try:
            transport = SerialTransport(self.port, self.baud)
            info = query_running_info(
                transport, timeout=self.timeout,
                cancel_event=self._cancel_event)
        except Exception as exc:
            if not self._cancel_event.is_set():
                error_text = f"{type(exc).__name__}: {exc}"
        finally:
            if transport is not None:
                transport.close()

        if self._cancel_event.is_set():
            self.cancelled.emit()
        elif error_text is not None:
            self.failed.emit(error_text)
        elif info is not None:
            self.done.emit(info)


class OtaHostWindow(QMainWindow):
    def __init__(self, initial_port: str | None,
                 initial_image: str | None,
                 initial_baud: str = "115200"):
        super().__init__()
        self.setWindowTitle("STM32 OTA 上位机")
        self.resize(920, 640)
        self.setMinimumSize(780, 520)

        self.running = False
        self.worker: OtaWorker | None = None
        self.initial_port = initial_port or ""

        self.query_running = False
        self.query_worker: OtaQueryWorker | None = None
        self._query_gate_open = False
        self._start_after_query = False
        self._pending_update = None
        self._auto_query_done = False

        self._build_ui()
        self.refresh_ports()
        if initial_port:
            self.port_combo.setEditText(initial_port)
        if initial_baud:
            if self.baud_combo.findText(initial_baud) < 0:
                self.baud_combo.addItem(initial_baud)
            self.baud_combo.setCurrentText(initial_baud)
        if initial_image:
            self.image_edit.setText(initial_image)
            self.load_image_info(initial_image, silent=True)

        QTimer.singleShot(200, self._auto_query_on_startup)
        QTimer.singleShot(3000, self._open_query_gate)

    def _build_ui(self) -> None:
        central = QWidget(self)
        self.setCentralWidget(central)
        root = QVBoxLayout(central)

        conn_box = QGroupBox("连接与固件")
        conn_layout = QVBoxLayout(conn_box)

        top = QHBoxLayout()
        top.addWidget(QLabel("串口:"))
        self.port_combo = QComboBox()
        self.port_combo.setEditable(True)
        top.addWidget(self.port_combo, 1)
        self.refresh_button = QPushButton("刷新")
        self.refresh_button.clicked.connect(self.refresh_ports)
        top.addWidget(self.refresh_button)
        top.addSpacing(12)
        top.addWidget(QLabel("波特率:"))
        self.baud_combo = QComboBox()
        self.baud_combo.setEditable(True)
        self.baud_combo.addItems(("115200", "230400", "460800", "921600"))
        top.addWidget(self.baud_combo)
        conn_layout.addLayout(top)

        firmware_row = QHBoxLayout()
        firmware_row.addWidget(QLabel("固件:"))
        self.image_edit = QLineEdit()
        firmware_row.addWidget(self.image_edit, 1)
        self.browse_button = QPushButton("浏览...")
        self.browse_button.clicked.connect(self.browse_image)
        firmware_row.addWidget(self.browse_button)
        conn_layout.addLayout(firmware_row)

        self.info_label = QLabel("未选择固件")
        self.info_label.setWordWrap(True)
        conn_layout.addWidget(self.info_label)
        root.addWidget(conn_box)

        query_box = QGroupBox("当前运行分区")
        query_layout = QVBoxLayout(query_box)
        query_row = QHBoxLayout()
        self.query_button = QPushButton("查询当前分区")
        self.query_button.setEnabled(False)
        self.query_button.setToolTip("启动后 3 秒内以及 OTA 升级期间不可查询")
        self.query_button.clicked.connect(self.start_query)
        query_row.addWidget(self.query_button)
        self.partition_label = QLabel("当前运行分区：尚未查询")
        query_row.addWidget(self.partition_label, 1)
        query_layout.addLayout(query_row)
        self.partition_detail_label = QLabel(
            "启动时会自动查询一次；OTA 完成后请重新查询。")
        self.partition_detail_label.setWordWrap(True)
        query_layout.addWidget(self.partition_detail_label)
        root.addWidget(query_box)

        progress_box = QGroupBox("升级进度")
        progress_layout = QVBoxLayout(progress_box)
        progress_row = QHBoxLayout()
        self.progress_bar = QProgressBar()
        self.progress_bar.setRange(0, 100)
        self.progress_bar.setValue(0)
        progress_row.addWidget(self.progress_bar, 1)
        self.percent_label = QLabel("0%")
        self.percent_label.setMinimumWidth(48)
        progress_row.addWidget(self.percent_label)
        progress_layout.addLayout(progress_row)
        self.status_label = QLabel("就绪")
        progress_layout.addWidget(self.status_label)
        root.addWidget(progress_box)

        actions = QHBoxLayout()
        self.start_button = QPushButton("开始升级")
        self.start_button.clicked.connect(self.start_update)
        actions.addWidget(self.start_button)
        clear_button = QPushButton("清空日志")
        clear_button.clicked.connect(self.clear_log)
        actions.addWidget(clear_button)
        actions.addStretch(1)
        root.addLayout(actions)

        log_box = QGroupBox("日志")
        log_layout = QVBoxLayout(log_box)
        self.log_view = QPlainTextEdit()
        self.log_view.setReadOnly(True)
        self.log_view.setMaximumBlockCount(3000)
        font = QFont("Monospace")
        font.setStyleHint(QFont.StyleHint.Monospace)
        self.log_view.setFont(font)
        log_layout.addWidget(self.log_view)
        root.addWidget(log_box, 1)

    def refresh_ports(self) -> None:
        ports = list_serial_ports()
        current = self.port_combo.currentText().strip()
        self.port_combo.blockSignals(True)
        self.port_combo.clear()
        self.port_combo.addItems(ports)
        if current and current in ports:
            self.port_combo.setCurrentText(current)
        elif ports:
            self.port_combo.setCurrentIndex(0)
        elif current:
            self.port_combo.setEditText(current)
        elif self.initial_port and self.initial_port not in ports:
            self.port_combo.setEditText(self.initial_port)
        self.port_combo.blockSignals(False)

    def browse_image(self) -> None:
        path, _ = QFileDialog.getOpenFileName(
            self, "选择固件文件", "",
            "固件二进制 (*.bin);;所有文件 (*)")
        if path:
            self.image_edit.setText(path)
            self.load_image_info(path)

    def load_image_info(self, path: str, silent: bool = False) -> bool:
        try:
            _, _, info = _load_image(path)
        except (OSError, ImageValidationError) as exc:
            self.info_label.setText(f"固件无效: {exc}")
            if not silent:
                QMessageBox.critical(self, "固件检查失败", str(exc))
            return False
        self.info_label.setText(
            f"大小: {info.size} 字节   CRC32: 0x{info.crc32:08X}   "
            f"MSP: 0x{info.initial_msp:08X}   Reset: 0x{info.reset_handler:08X}")
        return True

    def append_log(self, message: str) -> None:
        stamp = time.strftime("%H:%M:%S")
        for line in message.splitlines() or [""]:
            self.log_view.appendPlainText(f"[{stamp}] {line}")
        scroll = self.log_view.verticalScrollBar()
        scroll.setValue(scroll.maximum())

    def clear_log(self) -> None:
        self.log_view.clear()

    def _refresh_query_button(self) -> None:
        self.query_button.setEnabled(
            self._query_gate_open
            and not self.running
            and not self.query_running)

    def _open_query_gate(self) -> None:
        self._query_gate_open = True
        self._refresh_query_button()

    def _begin_query(self, port: str, baud: int) -> None:
        self.query_running = True
        worker = OtaQueryWorker(port, baud)
        worker.done.connect(self.on_query_done)
        worker.failed.connect(self.on_query_failed)
        worker.cancelled.connect(self.on_query_cancelled)
        worker.finished.connect(self.on_query_worker_finished)
        self.query_worker = worker
        self._refresh_query_button()
        self.status_label.setText("正在查询当前运行分区...")
        worker.start()

    def _auto_query_on_startup(self) -> None:
        if self._auto_query_done:
            return
        self._auto_query_done = True
        if self.running or self.query_running:
            self.append_log("启动自动查询已跳过：OTA 已开始。")
            return
        port = self.port_combo.currentText().strip()
        if not port:
            self.append_log("启动自动查询已跳过：未找到可用串口。")
            return
        try:
            baud = int(self.baud_combo.currentText())
        except ValueError:
            self.append_log("启动自动查询已跳过：波特率无效。")
            return
        self.append_log(f"启动自动查询当前运行分区: {port} @ {baud}")
        self._begin_query(port, baud)

    def start_query(self) -> None:
        if not self._query_gate_open or self.running or self.query_running:
            return
        port = self.port_combo.currentText().strip()
        if not port:
            QMessageBox.warning(self, "缺少串口", "请选择或输入串口设备")
            return
        try:
            baud = int(self.baud_combo.currentText())
        except ValueError:
            QMessageBox.critical(self, "波特率错误", "波特率必须是整数")
            return
        self.append_log(f"查询当前运行分区: {port} @ {baud}")
        self._begin_query(port, baud)

    def on_query_done(self, info) -> None:
        description = describe_running_info(info)
        lines = description.splitlines()
        if lines:
            self.partition_label.setText(lines[0])
            self.partition_detail_label.setText("\n".join(lines[1:]))
        self.append_log(description)
        if not self.running:
            self.status_label.setText("分区查询完成")

    def on_query_failed(self, message: str) -> None:
        self.partition_label.setText("当前运行分区：查询失败")
        self.partition_detail_label.setText(
            "请确认设备正在运行 APP、串口选择正确后重试。")
        self.append_log(f"分区查询失败: {message}")
        if not self.running:
            self.status_label.setText("分区查询失败")

    def on_query_cancelled(self) -> None:
        self.append_log("分区查询已取消（OTA 优先）。")

    def on_query_worker_finished(self) -> None:
        self.query_worker = None
        self.query_running = False
        pending = self._pending_update
        should_start = self._start_after_query and pending is not None
        self._pending_update = None
        self._start_after_query = False
        if should_start:
            self._begin_update(*pending)
        else:
            self._refresh_query_button()

    def _invalidate_running_info(self) -> None:
        self.partition_label.setText("当前运行分区：升级后待重新查询")
        self.partition_detail_label.setText(
            "升级流程已结束，请重新点击“查询当前分区”确认当前运行分区。")

    def start_update(self) -> None:
        if self.running or self._start_after_query:
            return
        port = self.port_combo.currentText().strip()
        path = self.image_edit.text().strip()
        if not port:
            QMessageBox.warning(self, "缺少串口", "请选择或输入串口设备")
            return
        if not path:
            QMessageBox.warning(self, "缺少固件", "请选择要升级的 .bin 文件")
            return
        try:
            _, image, info = _load_image(path)
        except (OSError, ImageValidationError) as exc:
            QMessageBox.critical(self, "固件检查失败", str(exc))
            return
        try:
            baud = int(self.baud_combo.currentText())
        except ValueError:
            QMessageBox.critical(self, "波特率错误", "波特率必须是整数")
            return

        if self.query_running:
            self._pending_update = (port, baud, path, image, info)
            self._start_after_query = True
            self.start_button.setEnabled(False)
            self.status_label.setText("等待分区查询结束后开始升级...")
            self.append_log("分区查询仍在进行：取消查询，随后开始 OTA。")
            if self.query_worker is not None:
                self.query_worker.cancel()
            return

        self._begin_update(port, baud, path, image, info)

    def _begin_update(self, port: str, baud: int, path: str,
                      image: bytes, info) -> None:
        self.info_label.setText(
            f"大小: {info.size} 字节   CRC32: 0x{info.crc32:08X}   "
            f"MSP: 0x{info.initial_msp:08X}   Reset: 0x{info.reset_handler:08X}")
        self.running = True
        self.start_button.setEnabled(False)
        self._refresh_query_button()
        self.progress_bar.setValue(0)
        self.percent_label.setText("0%")
        self.status_label.setText("升级中...")
        self.append_log(f"开始升级: {path} ({info.size} 字节)")
        self.append_log(f"串口: {port} @ {baud}")

        worker = OtaWorker(port, baud, image)
        worker.log.connect(self.append_log)
        worker.progress.connect(self.on_progress)
        worker.done.connect(self.on_done)
        worker.failed.connect(self.on_failed)
        worker.finished.connect(self.on_worker_finished)
        self.worker = worker
        worker.start()

    def on_progress(self, done: int, total: int) -> None:
        if total <= 0:
            return
        percent = int(done * 100 / total)
        self.progress_bar.setValue(percent)
        self.percent_label.setText(f"{percent}%")

    def on_done(self, result) -> None:
        self.append_log(f"结果: {result.message}")
        if result.status == STATUS_VERIFIED:
            self.progress_bar.setValue(100)
            self.percent_label.setText("100%")
            self.status_label.setText("升级完成（已确认）")
            QMessageBox.information(self, "升级完成", result.message)
        elif result.status == STATUS_ACCEPTED:
            self.status_label.setText("已发送，等待确认")
            QMessageBox.warning(self, "升级结果待确认", result.message)
        elif result.status == STATUS_FAILED:
            self.status_label.setText("升级失败")
            QMessageBox.critical(self, "升级失败", result.message)
        else:
            self.status_label.setText("完成状态未确认")
            QMessageBox.warning(self, "升级结果未确认", result.message)

    def on_failed(self, message: str) -> None:
        self.status_label.setText("升级失败")
        self.append_log(f"错误: {message}")
        self.append_log("如果已经发送了部分数据，设备可能需要复位后重新升级。")
        QMessageBox.critical(self, "升级失败", message)

    def on_worker_finished(self) -> None:
        self.worker = None
        self.running = False
        self.start_button.setEnabled(True)
        self._invalidate_running_info()
        self._refresh_query_button()

    def closeEvent(self, event) -> None:
        if self.running or self._start_after_query:
            QMessageBox.information(self, "正在升级", "升级进行中，请等待完成后再关闭窗口")
            event.ignore()
            return
        if self.query_running and self.query_worker is not None:
            self.append_log("关闭窗口：取消正在进行的查询。")
            self.query_worker.cancel()
            if not self.query_worker.wait(3000):
                QMessageBox.information(
                    self, "正在查询", "分区查询尚未结束，请稍候再关闭窗口")
                event.ignore()
                return
            self.query_worker = None
            self.query_running = False
        event.accept()


def run_gui(initial_port: str | None,
            initial_image: str | None,
            initial_baud: str = "115200") -> int:
    app = QApplication.instance() or QApplication(sys.argv)
    window = OtaHostWindow(initial_port, initial_image, initial_baud)
    window.show()
    return app.exec()
