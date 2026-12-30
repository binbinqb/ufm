"""PySide6 upgrade and test pages; author: binbina. No CAN on launch."""

from collections import deque
from async_trace import AsyncTrace
from datetime import datetime
from pathlib import Path
from threading import Event, Lock
import sys
import os

from PySide6.QtCore import QThread, QTimer, Signal
from PySide6.QtGui import QFont, QFontDatabase
from PySide6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QFormLayout, QHBoxLayout, QVBoxLayout,
    QComboBox, QSpinBox, QCheckBox, QLineEdit, QPushButton, QLabel,
    QPlainTextEdit, QProgressBar, QFileDialog, QTabWidget,
)

from boot_protocol import Status, BuildIdentity, IdentityReport, Progress, Cancelled, session, real_bus
from firmware_image import FirmwareImage
from product_profiles import ProductProfile, load_profiles
from simulation import SimulatedEcu, virtual_peer
from srecord_image import SRecordImage
from release_manifest import verify_app_manifest


class TraceBuffer:
    """Worker threads enqueue actual CAN observations; GUI drains batches."""

    def __init__(self, limit: int = 8000) -> None:
        self.lock = Lock()
        self.items: deque[str] = deque(maxlen=limit)
        self.dropped = 0

    def push(self, text: str) -> None:
        with self.lock:
            if len(self.items) == self.items.maxlen:
                self.dropped += 1
            self.items.append(text)

    def drain(self, limit: int = 1000) -> list[str]:
        with self.lock:
            result = []
            if self.dropped:
                result.append(f"[日志缓冲] 已丢弃 {self.dropped} 条早期显示记录")
                self.dropped = 0
            for _ in range(min(limit, len(self.items))):
                result.append(self.items.popleft())
            return result


def preflight(driver_path: str, app_path: str, manifest_path: str = "") -> tuple[SRecordImage, FirmwareImage]:
    """Both artifacts are parsed; only APP obtains V1 image qualification."""
    if Path(driver_path).resolve() == Path(app_path).resolve():
        raise ValueError("FlashDriver 与 APP 必须独立选择")
    try:
        driver = SRecordImage.open(driver_path)
    except (OSError, UnicodeError, ValueError) as error:
        raise ValueError(f"FlashDriver SREC：{error}") from error
    try:
        if manifest_path:
            checked = verify_app_manifest(manifest_path, app_path)
            app, image = checked.record, checked.image
        else:
            app = SRecordImage.open(app_path)
            image = FirmwareImage.from_srecord(app)
    except (OSError, UnicodeError, ValueError) as error:
        raise ValueError(f"APP SREC：{error}") from error
    if driver == app:
        raise ValueError("两个 SREC 内容相同，不能充当不同角色")
    return driver, image


class Operation(QThread):
    status = Signal(object)
    progress = Signal(object)
    error = Signal(str)
    success = Signal()

    def __init__(self, profile: ProductProfile, real: bool, confirmed: bool, channel: int,
                 ecu: SimulatedEcu, image: FirmwareImage | None, trace: TraceBuffer, log_path: Path | None = None) -> None:
        super().__init__()
        self.profile, self.real, self.confirmed, self.channel = profile, real, confirmed, channel
        self.ecu, self.image, self.trace = ecu, image, trace
        self.log_path = log_path
        self.cancel = Event()

    def run(self) -> None:
        try:
            if self.cancel.is_set():
                raise Cancelled()
            if self.real:
                if self.image is not None or not self.confirmed or not self.profile.real_query_allowed:
                    raise RuntimeError("真实模式仅开放已确认 EVB 的只读查询；不允许双镜像升级")
                context = real_bus(self.channel, self.profile.bitrate)
            else:
                context = virtual_peer(self.ecu.request, tx_id=self.profile.tx_id, rx_id=self.profile.rx_id)
            with AsyncTrace(self.log_path) as log:
                def record(line):
                    log.push(line)
                    self.trace.push(line)

                with context as bus, session(bus, self.cancel, tx_id=self.profile.tx_id,
                                             rx_id=self.profile.rx_id, trace=record) as client:
                    if self.image is not None:
                        client.download(self.image, self.progress.emit, from_app=self.ecu.running_app)
                    else:
                        result = client.query_identity()
            if self.log_path is not None:
                self.trace.push(f"已保存 {log.written} 条 CAN 记录到 {self.log_path}")
            if self.image is not None:
                self.success.emit()
            else:
                self.status.emit(result)
        except Cancelled:
            self.error.emit("已停止等待；不重发。已提交的 ECU 作业不保证撤销。")
        except Exception as error:
            self.error.emit(f"未完成：{error}。不会自动重试。")


class BootWindow(QMainWindow):
    def __init__(self, profiles: list[ProductProfile] | None = None) -> None:
        super().__init__()
        self.profiles = load_profiles() if profiles is None else profiles
        self.setWindowTitle("UFM | 通用 CAN 上位机 · 升级页面")
        self.resize(1080, 750)
        self.ecu = SimulatedEcu()
        self.worker: Operation | None = None
        self.last_real_status: Status | None = None
        self.closing = False
        self.trace = TraceBuffer()

        root = QWidget()
        self.setCentralWidget(root)
        layout = QVBoxLayout(root)
        layout.setContentsMargins(16, 12, 16, 12)
        layout.setSpacing(9)
        title = QLabel("UFM 通用 CAN 上位机")
        title.setStyleSheet("font-size: 19px; font-weight: 600; color: #18304a;")
        layout.addWidget(title)
        config = QFormLayout()
        layout.addLayout(config)
        self.product = QComboBox()
        self.product.addItems([p.product_name for p in self.profiles])
        self.ids = QLabel()
        config.addRow("产品", self.product)
        config.addRow("主机发送 / 接收 / 波特率", self.ids)
        self.mode = QComboBox()
        self.mode.addItems(["模拟（默认，无硬件）", "Kvaser（只读台架查询）"])
        self.channel = QSpinBox()
        self.channel.setRange(0, 255)
        self.channel.setFixedWidth(90)
        self.confirmed = QCheckBox("已确认独立 EVB，无实车及功率负载")
        row = QHBoxLayout()
        for widget in (self.mode, QLabel("CANlib 索引"), self.channel, self.confirmed):
            row.addWidget(widget)
        config.addRow("连接", row)
        self.banner = QLabel()
        self.banner.setWordWrap(True)
        layout.addWidget(self.banner)

        tabs = QTabWidget()
        layout.addWidget(tabs)
        download = QWidget()
        form = QFormLayout(download)
        self.driver, self.driver_pick = self.file_row(form, "FlashDriver SREC")
        self.app_path, self.app_pick = self.file_row(form, "APP SREC")
        self.manifest = QLineEdit()
        self.manifest.setReadOnly(True)
        self.manifest_pick = QPushButton("选择…")
        self.manifest_clear = QPushButton("移除")
        row = QHBoxLayout()
        for widget in (self.manifest, self.manifest_pick, self.manifest_clear):
            row.addWidget(widget)
        form.addRow("APP 清单（可选）", row)
        self.driver_result = QLabel("未检查；独立 Driver 资格待实施")
        self.app_result = QLabel("未检查")
        form.addRow("FlashDriver 检查", self.driver_result)
        form.addRow("APP 检查", self.app_result)
        self.manifest_result = QLabel("未选择；不授予真实升级许可")
        form.addRow("清单检查", self.manifest_result)
        self.write = QPushButton("预检并模拟 APP 下载")
        self.stop = QPushButton("停止")
        self.reset = QPushButton("重置模拟 ECU")
        row = QHBoxLayout()
        for widget in (self.write, self.stop, self.reset):
            row.addWidget(widget)
        form.addRow(row)
        self.bar = QProgressBar()
        self.bar.setValue(0)
        self.bar.setFormat("%p%")
        form.addRow("进度", self.bar)
        tabs.addTab(download, "下载")

        testing = QWidget()
        test_layout = QVBoxLayout(testing)
        self.query = QPushButton("读取 ECU 身份 / 升级许可 / 软件版本")
        test_layout.addWidget(self.query)
        self.identity = QLabel("未查询。F189 是 V1 协议版本，不是 APP/Boot 构建版本。")
        self.identity.setWordWrap(True)
        test_layout.addWidget(self.identity)
        self.boot_version = QLabel("Boot 软件版本：未查询；构建短标识：未查询")
        self.app_version = QLabel("APP 软件版本：未查询；构建短标识：未查询")
        test_layout.addWidget(self.boot_version)
        test_layout.addWidget(self.app_version)
        test_layout.addWidget(QLabel("F1B0–F1B3：独立 EVB 只读版本查询已通过；ECC 与其他产品待验。构建短标识非认证。"))
        for title in ("会话切换（待协议）", "EOL 服务（待产品定义）"):
            button = QPushButton(title)
            button.setEnabled(False)
            test_layout.addWidget(button)
        test_layout.addStretch(1)
        tabs.addTab(testing, "测试")
        self.test_stop = QPushButton("停止当前操作")
        test_layout.addWidget(self.test_stop)

        row = QHBoxLayout()
        row.addWidget(QLabel("通信与操作日志（本地时间 / 毫秒）"))
        clear = QPushButton("清空显示")
        clear.clicked.connect(self.clear_log)
        row.addStretch(1)
        self.save_trace = QCheckBox("异步保存 CAN 日志")
        row.addWidget(self.save_trace)
        row.addWidget(clear)
        layout.addLayout(row)
        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setLineWrapMode(QPlainTextEdit.LineWrapMode.NoWrap)
        self.log.document().setMaximumBlockCount(5000)
        layout.addWidget(self.log, 1)

        self.product.currentIndexChanged.connect(self.product_changed)
        self.mode.currentIndexChanged.connect(self.mode_changed)
        self.channel.valueChanged.connect(self.config_changed)
        self.confirmed.toggled.connect(self.revoke)
        self.driver.textChanged.connect(self.files_changed)
        self.app_path.textChanged.connect(self.files_changed)
        self.manifest.textChanged.connect(self.files_changed)
        self.manifest_pick.clicked.connect(self.pick_manifest)
        self.manifest_clear.clicked.connect(self.manifest.clear)
        self.driver_pick.clicked.connect(lambda: self.pick(self.driver))
        self.app_pick.clicked.connect(lambda: self.pick(self.app_path))
        self.write.clicked.connect(lambda: self.start(True))
        self.query.clicked.connect(lambda: self.start(False))
        self.stop.clicked.connect(self.cancel)
        self.test_stop.clicked.connect(self.cancel)
        self.reset.clicked.connect(self.reset_sim)
        self.timer = QTimer(self)
        self.timer.setInterval(50)
        self.timer.timeout.connect(self.drain_trace)
        self.timer.start()
        self.refresh()
        self.add_log("默认模拟。独立 EVB 只读版本查询已通过；FlashDriver 仅格式预检，真实下载未放行。")

    @staticmethod
    def file_row(form: QFormLayout, label: str) -> tuple[QLineEdit, QPushButton]:
        field = QLineEdit()
        field.setReadOnly(True)
        pick = QPushButton("选择…")
        row = QHBoxLayout()
        row.addWidget(field)
        row.addWidget(pick)
        form.addRow(label, row)
        return field, pick

    @property
    def profile(self) -> ProductProfile:
        return self.profiles[self.product.currentIndex()]

    @property
    def real(self) -> bool:
        return self.mode.currentIndex() == 1

    def revoke(self) -> None:
        self.last_real_status = None
        self.identity.setText("配置/授权已变更，须重新查询。")
        self.boot_version.setText("Boot 软件版本：未查询；构建短标识：未查询")
        self.app_version.setText("APP 软件版本：未查询；构建短标识：未查询")
        self.refresh()

    def config_changed(self) -> None:
        self.confirmed.setChecked(False)
        self.revoke()

    def product_changed(self) -> None:
        self.ecu = SimulatedEcu()
        self.config_changed()

    def mode_changed(self) -> None:
        self.config_changed()

    def files_changed(self) -> None:
        self.driver_result.setText("未检查；独立 Driver 资格待实施")
        self.app_result.setText("未检查")
        self.manifest_result.setText("未检查；不授予真实升级许可")
        self.bar.setValue(0)
        self.revoke()

    def refresh(self) -> None:
        idle = self.worker is None
        p = self.profile
        self.ids.setText(f"TX 0x{p.tx_id:03X} / RX 0x{p.rx_id:03X} / {p.bitrate // 1000} kbps")
        for widget in (self.product, self.mode, self.driver_pick, self.app_pick, self.manifest_pick, self.manifest_clear):
            widget.setEnabled(idle)
        self.save_trace.setEnabled(idle)
        self.channel.setEnabled(idle and self.real and p.real_query_allowed)
        self.confirmed.setEnabled(idle and self.real and p.real_query_allowed)
        self.query.setEnabled(idle and (not self.real or (self.confirmed.isChecked() and p.real_query_allowed)))
        self.write.setEnabled(idle and not self.real and bool(self.driver.text()) and bool(self.app_path.text()))
        self.stop.setEnabled(not idle)
        self.test_stop.setEnabled(not idle)
        self.reset.setEnabled(idle and not self.real)
        if self.real:
            self.banner.setStyleSheet("color: #a32323;")
            if not p.real_query_allowed:
                self.banner.setText("当前产品仅用于模拟；禁止真实 CAN。")
            else:
                self.banner.setText("真实双产物升级未开放；仅允许明确确认台架后的现有只读查询。")
            self.write.setText("真实下载未放行")
        else:
            self.banner.setStyleSheet("")
            self.banner.setText("模拟：FlashDriver 只做 SREC 格式预检，APP 走 V1 虚拟 CAN；无实际擦写。")
            self.write.setText("预检并模拟 APP 下载")

    def pick(self, field: QLineEdit) -> None:
        path, _ = QFileDialog.getOpenFileName(self, "选择 Motorola S-record", "",
                                               "S-record (*.srec *.s19 *.s28 *.s37 *.mot)")
        if path:
            field.setText(path)

    def pick_manifest(self) -> None:
        path, _ = QFileDialog.getOpenFileName(self, "选择 BL01 APP 发布清单", "", "JSON (*.json)")
        if path:
            self.manifest.setText(path)

    def start(self, programming: bool) -> None:
        if self.worker is not None or (programming and (self.real or not self.write.isEnabled())):
            return
        if self.real and not self.query.isEnabled():
            return
        image = None
        self.bar.setValue(0)
        if programming:
            try:
                driver, image = preflight(self.driver.text(), self.app_path.text(), self.manifest.text())
                self.driver_result.setText(f"格式合格：{driver.size} B，0x{driver.start:X}–0x{driver.end - 1:X}；独立资格待实施")
                self.app_result.setText(f"APP 预检合格：{len(image.data)} B，CRC32={image.crc:08X}")
                if self.manifest.text():
                    self.manifest_result.setText("SREC/BIN 和归一 SHA256/CRC 匹配；完整性非认证，源/输入摘要仅声明")
                else:
                    self.manifest_result.setText("未选择；保持原有 APP-only 模拟，不授予真实升级许可")
                self.bar.setValue(10)
                self.add_log("双文件预检通过；不装载/执行 Driver，仅开始 APP-only 虚拟下载。")
            except Exception as error:
                self.driver_result.setText("预检未完成/失败；未执行 Driver")
                self.app_result.setText("预检未完成/失败")
                self.manifest_result.setText("预检未完成；不授予真实升级许可")
                self.add_log(f"文件预检失败，未发送 CAN：{error}")
                return
        if not programming:
            self.revoke()
            self.identity.setText("正在查询；上一结果已清除。")
        self.last_real_status = None
        log_path = None
        if self.save_trace.isChecked():
            folder = QFileDialog.getExistingDirectory(self, "选择本次通信日志目录")
            if not folder:
                self.add_log("已取消操作，未发送 CAN")
                return
            log_path = Path(folder) / datetime.now().strftime("can-%Y%m%d-%H%M%S-%f.txt")
        self.worker = Operation(self.profile, self.real, self.confirmed.isChecked(), self.channel.value(),
                                self.ecu, image, self.trace, log_path)
        self.worker.status.connect(self.show_status)
        self.worker.progress.connect(self.show_progress)
        self.worker.error.connect(self.show_error)
        self.worker.success.connect(self.show_success)
        self.worker.finished.connect(self.finished)
        self.refresh()
        self.worker.start()

    @staticmethod
    def describe_build(role: str, identity: BuildIdentity) -> str:
        version = "不可用（记录缺失或未提供）"
        if identity.version is not None:
            version = ".".join(map(str, identity.version))
        digest = "不可用"
        if identity.build_id is not None:
            digest = identity.build_id.hex().upper()
        return f"{role} 软件版本：{version}；构建短标识：{digest}"

    def show_status(self, report: IdentityReport) -> None:
        status = report.status
        self.boot_version.setText(self.describe_build("Boot", report.boot))
        self.app_version.setText(self.describe_build("APP", report.app))
        if self.real:
            self.last_real_status = status
        role = "APP" if status.role == 0xA0 else "BOOT"
        version = ".".join(map(str, status.version))
        message = f"{role} · F189 协议版本 {version}（非构建版本）"
        if role == "BOOT":
            valid = "已确认有效" if status.valid else "未确认有效（可能未冷验）"
            message += f"，许可={status.gate}，APP {valid}，状态={status.state}"
        self.identity.setText(message)
        self.add_log(message)

    def show_error(self, text: str) -> None:
        if self.worker is not None and self.worker.image is None:
            self.identity.setText("身份查询未完成；不要使用旧结果。")
        self.add_log(text)

    def show_progress(self, progress: Progress) -> None:
        self.bar.setValue(10 + progress.accepted * 89 // progress.total)
        if progress.accepted in (0, progress.total) or progress.accepted % 16384 == 0:
            self.add_log(f"APP 模拟 {progress.accepted}/{progress.total} B：{progress.message}")

    def show_success(self) -> None:
        self.bar.setValue(100)
        self.add_log("APP-only 虚拟下载完成。未执行 FlashDriver；真实双产物升级仍待实施。")

    def finished(self) -> None:
        old = self.worker
        self.worker = None
        self.drain_trace()
        self.refresh()
        if old is not None:
            old.deleteLater()
        if self.closing:
            self.close()

    def cancel(self) -> None:
        if self.worker is not None:
            self.stop.setEnabled(False)
            self.test_stop.setEnabled(False)
            self.worker.cancel.set()

    def reset_sim(self) -> None:
        self.ecu = SimulatedEcu()
        self.bar.setValue(0)
        self.revoke()
        self.add_log("模拟 ECU 已重置。")

    def add_log(self, text: str) -> None:
        self.log.appendPlainText(f"[{datetime.now().strftime('%H:%M:%S.%f')[:-3]}] {text}")

    def drain_trace(self) -> None:
        lines = self.trace.drain()
        if lines:
            self.log.appendPlainText("\n".join(lines))

    def clear_log(self) -> None:
        self.log.clear()
        with self.trace.lock:
            self.trace.items.clear()
            self.trace.dropped = 0

    def closeEvent(self, event) -> None:
        if self.worker is None:
            event.accept()
        else:
            self.closing = True
            self.cancel()
            event.ignore()

    def smoke(self) -> None:
        assert not self.real and self.query.isEnabled() and not self.write.isEnabled()
        self.driver.setText("driver.srec")
        self.app_path.setText("app.srec")
        assert self.write.isEnabled()
        self.mode.setCurrentIndex(1)
        self.confirmed.setChecked(True)
        assert self.query.isEnabled() and not self.write.isEnabled()
        self.last_real_status = Status(0xB0, (1, 0, 0), True, False, 0)
        self.refresh()
        assert not self.write.isEnabled()
        self.product.setCurrentIndex(1)
        assert not self.confirmed.isChecked() and not self.query.isEnabled() and not self.write.isEnabled()


def configure_appearance(app: QApplication) -> None:
    app.setStyle("Fusion")
    # Windows Qt normally resolves installed fonts automatically. Register the
    # local Chinese font explicitly for offscreen and clean-machine previews.
    if os.name == "nt":
        font_path = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts" / "msyh.ttc"
        if font_path.is_file() and QFontDatabase.addApplicationFont(str(font_path)) >= 0:
            app.setFont(QFont("Microsoft YaHei UI", 10))


if __name__ == "__main__":
    app = QApplication(sys.argv)
    configure_appearance(app)
    window = BootWindow()
    if "--smoke" in sys.argv:
        window.smoke()
        print("PASS Qt offline upgrade/test tab gate smoke")
        sys.exit(0)
    window.show()
    sys.exit(app.exec())
