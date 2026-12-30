"""CVM0146 V1/V2 UDS flows using can-isotp and udsoncan. Author: binbina."""

from contextlib import contextmanager
from dataclasses import dataclass
from datetime import datetime
from threading import Event
from time import monotonic, sleep
from typing import Callable, Iterator

import can
from can.interfaces.virtual import VirtualBus
import isotp
from udsoncan import MemoryLocation, DidCodec, configs, services
from udsoncan.client import Client
from udsoncan.connections import PythonIsoTpV2Connection
from udsoncan.exceptions import TimeoutException, NegativeResponseException

from driver_catalog import DRIVER_ABI, DRIVER_BASE, DriverPackage
from firmware_image import APP_START, FirmwareImage

REQUEST_ID = 0x7E0
RESPONSE_ID = 0x7E8
DRIVER_CAPABILITY_DID = 0xF1A1
BOOT_VERSION_DID = 0xF1B0
APP_VERSION_DID = 0xF1B1
BOOT_BUILD_DID = 0xF1B2
APP_BUILD_DID = 0xF1B3


class Cancelled(Exception):
    """Operator cancelled; never retry automatically."""


@dataclass(frozen=True, slots=True)
class Timing:
    first: float = 2.0
    pending: float = 5.5
    overall: float = 120.0
    frame: float = 1.0
    send: float = 6.0


@dataclass(frozen=True, slots=True)
class Status:
    role: int
    version: tuple[int, int, int]
    gate: bool | None = None
    valid: bool | None = None
    state: int | None = None

    @property
    def can_program(self) -> bool:
        return self.role == 0xB0 and self.version[0] in (1, 2) and self.gate is True and self.state in (0, 1, 5, 6)


@dataclass(frozen=True, slots=True)
class BuildIdentity:
    version: tuple[int, int, int] | None
    build_id: bytes | None


@dataclass(frozen=True, slots=True)
class IdentityReport:
    status: Status
    boot: BuildIdentity
    app: BuildIdentity


@dataclass(frozen=True, slots=True)
class Progress:
    accepted: int
    total: int
    message: str
    phase: str = "APP"


class Guard:
    """Carry backend faults/cancellation across the isotp's worker threads."""

    def __init__(self, cancel: Event) -> None:
        self.cancel = cancel
        self.fault: Exception | None = None

    def fail(self, error: Exception) -> None:
        if self.fault is None:
            self.fault = error

    def check(self) -> None:
        if self.cancel.is_set():
            raise Cancelled("操作已取消；不重试")
        if self.fault is not None:
            raise IOError(f"CAN/ISO-TP: {self.fault}") from self.fault


def frame_log(direction: str, msg: can.Message) -> str:
    now = datetime.now().strftime("%H:%M:%S.%f")[:-3]
    data = bytes(msg.data).hex(" ").upper()
    # A successful send has no adapter TX timestamp. Keep both clocks distinct.
    stamp = ""
    if direction == "CAN_RX" and msg.timestamp:
        stamp = f" rx_ts={msg.timestamp:.6f}"
    return f"[{now}]{stamp} {direction} ID=0x{msg.arbitration_id:03X} DLC={msg.dlc} {data}"


def make_stack(bus: can.BusABC, guard: Guard, timing: Timing, *, server: bool = False,
               tx_id: int = REQUEST_ID, rx_id: int = RESPONSE_ID,
               trace: Callable[[str], None] | None = None) -> isotp.TransportLayer:
    """Adapt python-can frame I/O only. isotp owns segmentation, flow control and timing."""
    if server:
        tx_id, rx_id = rx_id, tx_id

    def receive(timeout: float) -> isotp.CanMessage | None:
        deadline = monotonic() + timeout
        while True:
            if guard.cancel.is_set() or guard.fault is not None:
                sleep(min(0.02, max(0.0, timeout)))
                return None
            try:
                msg = bus.recv(max(0.0, deadline - monotonic()))
            except Exception as error:
                guard.fail(error)
                return None
            if msg is None:
                return None
            if not msg.is_rx:
                if monotonic() >= deadline:
                    return None
                continue
            if trace is not None:
                trace(frame_log("CAN_RX", msg))
            if msg.is_error_frame:
                guard.fail(IOError("收到 CAN 错误帧"))
                return None
            if msg.arbitration_id == rx_id and not msg.is_extended_id and not msg.is_remote_frame:
                if msg.is_fd or msg.dlc > 8 or msg.dlc != len(msg.data) or not msg.data:
                    guard.fail(ValueError("Classic CAN 诊断帧长度非法"))
                    return None
                return isotp.CanMessage(arbitration_id=msg.arbitration_id, dlc=msg.dlc, data=bytes(msg.data))
            if monotonic() >= deadline:
                return None

    def transmit(frame: isotp.CanMessage) -> None:
        if guard.cancel.is_set() or guard.fault is not None:
            return
        try:
            # Kvaser backend waits for its transmit queue with a bounded timeout.
            msg = can.Message(arbitration_id=frame.arbitration_id, is_extended_id=False, data=frame.data, check=True)
            bus.send(msg, timeout=0.25)
            if trace is not None:
                trace(frame_log("CAN_TX", msg))
        except Exception as error:
            guard.fail(error)

    return isotp.TransportLayer(rxfn=receive, txfn=transmit, error_handler=guard.fail,
                               address=isotp.Address(isotp.AddressingMode.Normal_11bits, txid=tx_id, rxid=rx_id),
                               read_timeout=0.02, params={
                                   "tx_padding": 0, "tx_data_length": 8, "tx_data_min_length": 8,
                                   "blocksize": 1, "stmin": 0, "wftmax": 3,
                                   "max_frame_size": 258, "blocking_send": True,
                                   "rx_flowcontrol_timeout": int(timing.frame * 1000),
                                   "rx_consecutive_frame_timeout": int(timing.frame * 1000),
                               })


class CheckedConnection(PythonIsoTpV2Connection):
    """Bound library send, and poll cancel/error inside its existing receive deadline."""

    def __init__(self, stack: isotp.TransportLayer, guard: Guard, timing: Timing) -> None:
        super().__init__(stack)
        self.guard = guard
        self.timing = timing

    def specific_send(self, payload: bytes, timeout: float | None = None) -> None:
        self.guard.check()
        try:
            super().specific_send(payload, timeout=self.timing.send)
        finally:
            self.guard.check()

    def specific_wait_frame(self, timeout: float | None = None) -> bytes:
        deadline = monotonic() + (timeout if timeout is not None else self.timing.overall)
        while True:
            self.guard.check()
            remaining = deadline - monotonic()
            if remaining <= 0:
                raise TimeoutException("ISO-TP response timeout")
            data = self.isotp_layer.recv(block=True, timeout=min(0.05, remaining))
            self.guard.check()
            if data is not None:
                if monotonic() > deadline:
                    raise TimeoutException("ISO-TP late response")
                return bytes(data)


class BootClient:
    def __init__(self, client: Client, guard: Guard, *, allow_programming: bool = False) -> None:
        self.allow_programming = allow_programming
        self.client = client
        self.guard = guard
        self.failed = False

    def _require(self, condition: bool, detail: str) -> None:
        if not condition:
            raise ValueError(detail)

    def _check(self) -> None:
        if self.failed:
            raise RuntimeError("连接事务已失败；必须重新建立并查询状态")
        self.guard.check()

    def query(self) -> Status:
        self._check()
        try:
            response = self.client.read_data_by_identifier(0xF189)
            data = response.data
            self._require(len(data) == 6 and data[:2] == b"\xf1\x89" and data[2] in (0xA0, 0xB0),
                          "ECU 身份响应非法")
            role, version = data[2], tuple(data[3:6])
            if role == 0xA0:
                return Status(role, version)
            response = self.client.read_data_by_identifier(0xF1A0)
            data = response.data
            self._require(len(data) == 5 and data[:2] == b"\xf1\xa0" and data[2] in (0, 1)
                          and data[3] in (0, 1) and data[4] <= 6, "ECU 升级许可/状态非法")
            return Status(role, version, bool(data[2]), bool(data[3]), data[4])
        except Exception:
            self.failed = True
            raise

    def _read_optional_identity(self, did: int) -> bytes | None:
        self._check()
        try:
            response = self.client.read_data_by_identifier(did)
        except NegativeResponseException as error:
            # The target omits unavailable records. Only NRC31 means unavailable;
            # timeout, malformed response or any other negative response is a failure.
            if error.response.code == 0x31:
                return None
            raise
        data = response.data
        self._require(len(data) == 6 and data[:2] == did.to_bytes(2, "big"), "构建身份 DID 应答非法")
        return data[2:]

    def _read_build_identity(self, version_did: int, build_did: int) -> BuildIdentity:
        raw = self._read_optional_identity(version_did)
        version = None
        if raw is not None:
            self._require(raw[0] == 1, "软件版本记录格式不支持")
            version = tuple(raw[1:4])
        build = self._read_optional_identity(build_did)
        return BuildIdentity(version, build)

    def query_identity(self) -> IdentityReport:
        status = self.query()
        # F189 is protocol compatibility only. Never substitute it for firmware version.
        if status.version[0] not in (1, 2):
            unavailable = BuildIdentity(None, None)
            return IdentityReport(status, unavailable, unavailable)
        try:
            boot = self._read_build_identity(BOOT_VERSION_DID, BOOT_BUILD_DID)
            app = self._read_build_identity(APP_VERSION_DID, APP_BUILD_DID)
            return IdentityReport(status, boot, app)
        except Exception:
            self.failed = True
            raise

    def enter_recovery(self) -> None:
        """Request one physical programming session in a fresh, enabled connection."""
        self._check()
        if not self.allow_programming:
            raise RuntimeError("当前连接未启用恢复编程")
        try:
            request = services.DiagnosticSessionControl.make_request(2)
            response = self.client.send_request(request, timeout=2)
            self._require(response is not None and response.data == b"\x02\x00\x32\x01\xf4",
                          "恢复会话响应非法")
        except Exception:
            self.failed = True
            raise

    def _verify_driver_binding(self, driver: DriverPackage) -> None:
        boot_id = self._read_optional_identity(BOOT_BUILD_DID)
        self._require(boot_id == driver.boot_id, "编程会话的 Boot 构建与 Driver 配套不符")
        response = self.client.read_data_by_identifier(DRIVER_CAPABILITY_DID)
        expected = DRIVER_CAPABILITY_DID.to_bytes(2, "big") + bytes([DRIVER_ABI]) + driver.digest[:4]
        self._require(response.data == expected, "Boot 的 Driver ABI 或短标识不匹配")

    def _transfer(self, address: int, data: bytes, crc: int, phase: str,
                  progress: Callable[[Progress], None]) -> None:
        self._check()
        # No retry. udsoncan waits for the matching pending NRC then final reply.
        response = self.client.request_download(MemoryLocation(address, len(data), 32, 32))
        self._require(response.data == b"\x20\x01\x02", f"{phase} 下载长度协商非法")
        for index, offset in enumerate(range(0, len(data), 256)):
            self._check()
            sequence = (index + 1) & 0xff
            block = data[offset:offset + 256]
            response = self.client.transfer_data(sequence, block)
            self._require(response.data == bytes([sequence]), f"{phase} 数据块应答非法")
            progress(Progress(offset + len(block), len(data), "数据块已确认", phase))
        message = "等待 APP 校验与持久提交"
        if phase == "Driver":
            message = "等待 Boot 完整校验并装载 Driver"
        progress(Progress(len(data), len(data), message, phase))
        self._check()
        # Both roles use the private IEEE CRC32 exit record, big endian.
        response = self.client.request_transfer_exit(crc.to_bytes(4, "big"))
        self._require(response.data == b"", f"{phase} 退出应答附带非法字段")

    def download(self, image: FirmwareImage, progress: Callable[[Progress], None] = lambda _: None, *,
                 from_app: bool = False, reset_after: bool = False, driver: DriverPackage | None = None,
                 recovery_session: bool = False) -> None:
        self._check()
        if not self.allow_programming:
            raise RuntimeError("当前连接未启用编程，不发送下载请求")
        try:
            major = 1
            if driver is not None:
                major = 2
            status = self.query()
            if from_app:
                self._require(status.role == 0xA0 and status.version[0] == 1, "需要兼容的 APP")
            else:
                self._require(status.can_program and status.version[0] == major,
                              "未获兼容 Boot 的升级许可，未请求擦除")
            if recovery_session:
                self._require(driver is not None and not from_app and status.state == 1,
                              "恢复会话未确认，未请求擦除")
            else:
                progress(Progress(0, len(image.data), "正在进入编程会话"))
                response = self.client.change_session(2)
                self._require(response.data == b"\x02\x00\x32\x01\xf4", "编程会话响应非法")
            if from_app or reset_after or driver is not None:
                status = self.query()
                self._require(status.can_program and status.version[0] == major and status.state == 1,
                              "Boot 未进入匹配的编程会话，未请求擦除")
            if driver is not None:
                self._verify_driver_binding(driver)
                progress(Progress(0, len(driver.data), "正在下载已匹配的 RAM Driver", "Driver"))
                self._transfer(DRIVER_BASE, driver.data, driver.crc, "Driver", progress)
                status = self.query()
                self._require(status.can_program and status.version[0] == 2 and status.state == 1,
                              "Driver 装载后编程许可失效，未请求擦除")
            progress(Progress(0, len(image.data), "请求擦除 APP；等待 ECU 确认"))
            self._transfer(APP_START, image.data, image.crc, "APP", progress)
            if from_app or reset_after:
                self._check()
                response = self.client.ecu_reset(1)
                self._require(response.data == bytes([1]), "ECU 复位响应非法")
                progress(Progress(len(image.data), len(image.data), "复位已确认，需复查 APP 身份"))
            else:
                progress(Progress(len(image.data), len(image.data), "ECU 已确认提交，未请求复位"))
        except Exception:
            self.failed = True
            raise


@contextmanager
def session(bus: can.BusABC, cancel: Event, timing: Timing = Timing(), *,
            tx_id: int = REQUEST_ID, rx_id: int = RESPONSE_ID,
            trace: Callable[[str], None] | None = None, programming: bool = False) -> Iterator[BootClient]:
    guard = Guard(cancel)
    guard.check()
    stack = make_stack(bus, guard, timing, tx_id=tx_id, rx_id=rx_id, trace=trace)
    conn = CheckedConnection(stack, guard, timing)
    config = dict(configs.default_client_config, data_identifiers={0xF189: DidCodec(">4s"), 0xF1A0: DidCodec(">3s"),
                                   DRIVER_CAPABILITY_DID: DidCodec(">5s"),
                                   BOOT_VERSION_DID: DidCodec(">4s"), APP_VERSION_DID: DidCodec(">4s"),
                                   BOOT_BUILD_DID: DidCodec(">4s"), APP_BUILD_DID: DidCodec(">4s")},
                  request_timeout=timing.overall, p2_timeout=timing.first, p2_star_timeout=timing.pending,
                  use_server_timing=False, tolerate_zero_padding=False)
    prior_error = None
    try:
        with Client(conn, config=config) as uds:
            yield BootClient(uds, guard, allow_programming=programming or isinstance(bus, VirtualBus))
    except BaseException as error:
        prior_error = error
        raise
    finally:
        # A failed or cancelled transaction cannot leave queued CAN TX behind.
        # The bus is caller-owned; flush before Kvaser shutdown.
        if not isinstance(bus, VirtualBus):
            try:
                bus.flush_tx_buffer()
            except Exception as cleanup_error:
                if prior_error is None:
                    raise
                prior_error.add_note(f"CAN 队列清理失败：{cleanup_error}")


@contextmanager
def real_bus(channel: int, bitrate: int) -> Iterator[can.BusABC]:
    with can.Bus(interface="kvaser", channel=channel, bitrate=bitrate, fd=False,
                 exclusive=True, accept_virtual=False, override_exclusive=False,
                 receive_own_messages=False, ignore_config=True) as bus:
        yield bus
