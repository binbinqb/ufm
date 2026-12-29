"""PySide6 Boot V1 operator UI; author: binbina. No CAN on launch."""

from datetime import datetime
from pathlib import Path
from threading import Event
import sys

from PySide6.QtCore import QThread, Signal
from PySide6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QFormLayout, QHBoxLayout, QVBoxLayout,
    QComboBox, QSpinBox, QCheckBox, QLineEdit, QPushButton, QLabel,
    QPlainTextEdit, QProgressBar, QFileDialog, QMessageBox,
)

from boot_protocol import Status, Progress, Cancelled, session, real_bus
from firmware_image import FirmwareImage
from simulation import SimulatedEcu, virtual_peer


class Operation(QThread):
    status = Signal(object)
    progress = Signal(object)
    error = Signal(str)
    success = Signal()

    def __init__(self, real: bool, channel: int, bitrate: int, ecu: SimulatedEcu,
                 image: FirmwareImage | None) -> None:
        super().__init__()
        self.real = real
        self.channel = channel
        self.bitrate = bitrate
        self.ecu = ecu
        self.image = image
        self.cancel = Event()

    def run(self) -> None:
        try:
            if self.cancel.is_set():
                raise Cancelled()
            if self.real:
                context = real_bus(self.channel, self.bitrate)
            else:
                context = virtual_peer(self.ecu.request)
            with context as bus, session(bus, self.cancel) as client:
                if self.image is not None:
                    client.download(self.image, self.progress.emit)
                else:
                    result = client.query()
            if self.image is not None:
                self.success.emit()
            else:
                self.status.emit(result)
        except Cancelled:
            self.error.emit("已停止发送；没有自动重试。保持供电，先查询设备状态。")
        except Exception as error:
            self.error.emit(f"操作未完成：{error}。未自动重试或回滚。保持供电，重新查询状态。")


class BootWindow(QMainWindow):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("UFM | CVM0146 CAN Boot V1")
        self.resize(900, 560)
        self.ecu = SimulatedEcu()
        self.worker: Operation | None = None
        self.last_real_status: Status | None = None
        self.closing = False

        root = QWidget()
        self.setCentralWidget(root)
        layout = QVBoxLayout(root)
        form = QFormLayout()
        layout.addLayout(form)
        self.mode = QComboBox()
        self.mode.addItems(["模拟（默认，无硬件）", "Kvaser（真实台架）"])
        self.channel = QSpinBox()
        self.channel.setRange(0, 255)
        self.bitrate = QComboBox()
        self.bitrate.addItems(["125", "250", "500", "1000"])
        self.bitrate.setCurrentText("500")
        self.confirmed = QCheckBox("已确认独立 EVB，无实车或功率负载")
        row = QHBoxLayout()
        for widget in (self.mode, QLabel("索引："), self.channel, QLabel("kbps："), self.bitrate, self.confirmed):
            row.addWidget(widget)
        form.addRow("连接", row)

        self.path = QLineEdit()
        self.path.setReadOnly(True)
        self.browse = QPushButton("选择 APP…")
        row = QHBoxLayout()
        row.addWidget(self.path)
        row.addWidget(self.browse)
        form.addRow("APP 文件", row)

        self.banner = QLabel()
        self.banner.setWordWrap(True)
        layout.addWidget(self.banner)
        self.query = QPushButton("读取 ECU 状态")
        self.write = QPushButton("模拟刷写")
        self.stop = QPushButton("停止等待")
        self.reset = QPushButton("重置模拟 ECU")
        row = QHBoxLayout()
        for button in (self.query, self.write, self.stop, self.reset):
            row.addWidget(button)
        layout.addLayout(row)
        self.bar = QProgressBar()
        layout.addWidget(self.bar)
        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.document().setMaximumBlockCount(2000)
        layout.addWidget(self.log)

        self.mode.currentIndexChanged.connect(self.mode_changed)
        self.channel.valueChanged.connect(self.invalidate)
        self.bitrate.currentIndexChanged.connect(self.invalidate)
        self.confirmed.toggled.connect(self.invalidate)
        self.path.textChanged.connect(self.invalidate)
        self.browse.clicked.connect(self.pick)
        self.query.clicked.connect(lambda: self.start(False))
        self.write.clicked.connect(lambda: self.start(True))
        self.stop.clicked.connect(self.cancel)
        self.reset.clicked.connect(self.reset_sim)
        self.refresh()
        self.add_log("默认模拟，未连接硬件。")

    @property
    def real(self) -> bool:
        return self.mode.currentIndex() == 1

    def mode_changed(self) -> None:
        self.confirmed.setChecked(False)
        self.invalidate()

    def invalidate(self) -> None:
        self.last_real_status = None
        self.refresh()

    def refresh(self) -> None:
        idle = self.worker is None
        for widget in (self.mode, self.browse):
            widget.setEnabled(idle)
        for widget in (self.channel, self.bitrate, self.confirmed):
            widget.setEnabled(idle and self.real)
        query_ok = idle and (not self.real or self.confirmed.isChecked())
        self.query.setEnabled(query_ok)
        permission = self.last_real_status is not None and self.last_real_status.can_program
        self.write.setEnabled(query_ok and bool(self.path.text()) and (not self.real or permission))
        self.stop.setEnabled(not idle)
        self.reset.setEnabled(idle and not self.real)
        if self.real:
            self.write.setText("擦除并刷写 APP…")
            self.banner.setStyleSheet("color: #a32323;")
            if self.last_real_status is None:
                self.banner.setText("真实台架：先读取身份与升级许可。禁止连接实车。")
            elif permission:
                self.banner.setText("ECU 报告升级许可；擦除前仍会再次核对。")
            else:
                self.banner.setText("ECU 未授权升级，仅可查询。")
        else:
            self.write.setText("模拟刷写")
            self.banner.setStyleSheet("")
            self.banner.setText("模拟模式：不打开 Kvaser。")

    def pick(self) -> None:
        path, _ = QFileDialog.getOpenFileName(self, "选择 APP，不可选择 Boot 固件", "",
                                               "APP 固件 (*.hex *.bin)")
        if path:
            self.path.setText(path)

    def start(self, programming: bool) -> None:
        if self.worker is not None:
            return
        if self.real and not self.confirmed.isChecked():
            return
        if programming and not self.write.isEnabled():
            return
        image = None
        if programming:
            try:
                image = FirmwareImage.open(self.path.text())
            except Exception as error:
                self.add_log(f"固件未通过离线预检：{error}；未连接 ECU。")
                return
            self.add_log(f"APP：{len(image.data)} B，CRC32={image.crc:08X}，地址 0x00010000")
            if self.real:
                selected = QMessageBox.warning(
                    self, "确认擦除 APP",
                    f"Kvaser 索引 {self.channel.value()}，{self.bitrate.currentText()} kbps\n"
                    f"{Path(self.path.text()).name}，{len(image.data)} B，CRC32={image.crc:08X}\n"
                    "旧 APP 将被擦除；无 A/B 和回滚。请确认物理维护许可、电源及备份。",
                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
                    QMessageBox.StandardButton.No)
                if selected != QMessageBox.StandardButton.Yes:
                    return
        self.last_real_status = None
        self.bar.setValue(0)
        self.worker = Operation(self.real, self.channel.value(), int(self.bitrate.currentText()) * 1000,
                                self.ecu, image)
        self.worker.status.connect(self.show_status)
        self.worker.progress.connect(self.show_progress)
        self.worker.error.connect(self.add_log)
        self.worker.success.connect(self.show_success)
        self.worker.finished.connect(self.finished)
        self.refresh()
        self.worker.start()

    def show_status(self, status: Status) -> None:
        if self.real:
            self.last_real_status = status
        version = ".".join(map(str, status.version))
        if status.role == 0xA0:
            self.add_log(f"APP V{version}（只读，禁止刷写）")
        else:
            gate = "已许可" if status.gate else "未许可（构建禁写或物理门未开）"
            valid = "已确认有效" if status.valid else "未确认有效（可能未冷验）"
            self.add_log(f"BOOT V{version}，升级 {gate}，APP {valid}，状态 {status.state}")

    def show_progress(self, progress: Progress) -> None:
        self.bar.setValue(progress.accepted * 100 // progress.total)
        if progress.accepted in (0, progress.total) or progress.accepted % 16384 == 0:
            self.add_log(f"{progress.accepted}/{progress.total} B：{progress.message}")

    def show_success(self) -> None:
        if self.real:
            self.add_log("提交确认。松开维护键，人工复位，然后查询 APP 身份。")
        else:
            self.add_log("模拟刷写成功；不是实板证据。")

    def finished(self) -> None:
        old = self.worker
        self.worker = None
        self.refresh()
        if old is not None:
            old.deleteLater()
        if self.closing:
            self.close()

    def cancel(self) -> None:
        if self.worker is not None:
            self.stop.setEnabled(False)
            self.worker.cancel.set()

    def reset_sim(self) -> None:
        self.ecu = SimulatedEcu()
        self.bar.setValue(0)
        self.add_log("模拟 ECU 已重置。")

    def add_log(self, text: str) -> None:
        self.log.appendPlainText(f"[{datetime.now():%H:%M:%S}] {text}")

    def closeEvent(self, event) -> None:
        if self.worker is None:
            event.accept()
        else:
            self.closing = True
            self.cancel()
            event.ignore()

    def smoke(self) -> None:
        assert not self.real and self.query.isEnabled() and not self.write.isEnabled()
        self.path.setText("offline.bin")
        self.mode.setCurrentIndex(1)
        self.confirmed.setChecked(True)
        assert not self.write.isEnabled()
        self.last_real_status = Status(0xB0, (1, 0, 0), False, False, 0)
        self.refresh()
        assert not self.write.isEnabled()
        self.last_real_status = Status(0xB0, (1, 0, 0), True, False, 0)
        self.refresh()
        assert self.write.isEnabled()
        self.channel.setValue(1)
        assert not self.write.isEnabled()


if __name__ == "__main__":
    app = QApplication(sys.argv)
    window = BootWindow()
    if "--smoke" in sys.argv:
        window.smoke()
        print("PASS Qt offline permission smoke")
        sys.exit(0)
    window.show()
    sys.exit(app.exec())
