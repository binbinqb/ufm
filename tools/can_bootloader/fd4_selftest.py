"""Offline V2 Driver catalog and single-APP flow regression. Author: binbina."""

from hashlib import sha256
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from threading import Event
from unittest.mock import Mock, patch
import unittest
import zlib

from udsoncan.exceptions import NegativeResponseException, TimeoutException

from app_selftest import file_text
from app_upgrade import image_identity, load_app, upgrade
from boot_protocol import session
from driver_catalog import CATALOG_SCHEMA, DRIVER_BASE, load_driver, load_recovery_drivers
from firmware_image import APP_START
from simulation import SimulatedEcu, virtual_peer
from upgrade_selftest import record

BUILD = bytes.fromhex("12345678")
DRIVER = bytes(range(256)) + bytes(range(17))


def srec(data: bytes, base: int = DRIVER_BASE, entry: int = DRIVER_BASE + 1) -> str:
    records = [record("3", base + i, data[i:i + 32]) for i in range(0, len(data), 32)]
    return "".join(records) + record("7", entry)


class SimulatedV2(SimulatedEcu):
    def __init__(self, starts_in_app: bool, app_build: bytes) -> None:
        super().__init__()
        self.running_app = starts_in_app
        self.app_build = app_build
        self.boot_build = BUILD
        self.changed_boot_build = None
        self.capability = bytes([2]) + sha256(DRIVER).digest()[:4]
        self.driver_rx = False
        self.driver_ready = False
        self.driver = bytearray()
        self.next_block = 1
        self.calls = []
        self.fail_driver = False
        self.drop_gate_after_driver = False
        self.boot_major = 2

    def request(self, pdu):
        self.calls.append(pdu)
        if pdu == b"\x22\xf1\x89" and not self.running_app:
            return [bytes([0x62, 0xf1, 0x89, 0xb0, self.boot_major, 0, 0])]
        if pdu == b"\x22\xf1\xb2":
            build = self.boot_build
            if not self.running_app and self.changed_boot_build is not None:
                build = self.changed_boot_build
            return [b"\x62\xf1\xb2" + build]
        if pdu == b"\x22\xf1\xb0":
            return [b"\x62\xf1\xb0\x01\x01\x00\x00"]
        if pdu == b"\x22\xf1\xb1" and self.running_app:
            return [b"\x62\xf1\xb1\x01\x01\x00\x00"]
        if pdu == b"\x22\xf1\xb3" and self.running_app:
            return [b"\x62\xf1\xb3" + self.app_build]
        if pdu == b"\x22\xf1\xa1" and not self.running_app:
            if self.capability is None:
                return [b"\x7f\x22\x31"]
            return [b"\x62\xf1\xa1" + self.capability]
        if pdu[:3] == b"\x34\x00\x44" and not self.running_app and self.gate and self.state == 1:
            address, length = struct.unpack(">II", pdu[3:])
            if address == DRIVER_BASE and length == len(DRIVER):
                self.driver_rx = True
                return [b"\x74\x20\x01\x02"]
            if address == APP_START and not self.driver_ready:
                return [b"\x7f\x34\x24"]
        if pdu[0] == 0x36 and self.driver_rx:
            size = min(256, len(DRIVER) - len(self.driver))
            if pdu[1] != self.next_block or len(pdu) != size + 2:
                return [b"\x7f\x36\x73"]
            self.driver.extend(pdu[2:])
            self.next_block += 1
            return [bytes([0x76, pdu[1]])]
        if pdu[0] == 0x37 and self.driver_rx:
            self.driver_rx = False
            if self.fail_driver or self.driver != DRIVER or int.from_bytes(pdu[1:], "big") != zlib.crc32(DRIVER):
                return [b"\x7f\x37\x72"]
            self.driver_ready = True
            if self.drop_gate_after_driver:
                self.gate = False
            return [b"\x77"]
        return super().request(pdu)


class DriverFlow(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.digest = sha256(DRIVER).hexdigest()
        self.folder = self.root / self.digest
        self.folder.mkdir()
        self.entry = {"boot_build_id": BUILD.hex(), "driver_sha256": self.digest}
        self.catalog = {"schema": CATALOG_SCHEMA, "entries": [self.entry]}
        self.manifest = dict(abi=2, base=DRIVER_BASE, entry=DRIVER_BASE + 1, buffer=0x2000A000,
                             length=len(DRIVER), sha256=self.digest, crc32=zlib.crc32(DRIVER),
                             execution_authorized=True)
        self.write_metadata()
        (self.folder / "driver.bin").write_bytes(DRIVER)
        (self.folder / "driver.srec").write_text(srec(DRIVER), encoding="ascii")
        app_path = self.root / "app.srec"
        app_path.write_text(file_text(), encoding="ascii")
        self.image, _ = load_app(app_path, True)
        self.app_build = image_identity(self.image).build_id

    def write_metadata(self):
        (self.root / "catalog.json").write_text(json.dumps(self.catalog), encoding="utf8")
        (self.folder / "driver.json").write_text(json.dumps(self.manifest), encoding="utf8")

    def transfer(self, ecu, *, recovery=False):
        cancel = Mock(wraps=Event())
        cancel.wait.return_value = False
        with patch("app_upgrade.load_driver", side_effect=lambda value: load_driver(value, self.root)), \
                patch("app_upgrade.load_recovery_drivers", side_effect=lambda: load_recovery_drivers(self.root)):
            with virtual_peer(ecu.request) as bus, session(bus, cancel) as client:
                return upgrade(client, self.image, Mock(), cancel, recovery=recovery)

    @staticmethod
    def addresses(ecu):
        return [int.from_bytes(pdu[3:7], "big") for pdu in ecu.calls if pdu[:3] == b"\x34\x00\x44"]

    def test_catalog_matches_payload(self):
        self.assertEqual(load_driver(BUILD, self.root).data, DRIVER)

    def test_experimental_manifest_not_loaded(self):
        self.manifest["execution_authorized"] = False
        self.write_metadata()
        with self.assertRaisesRegex(ValueError, "未获发布"):
            load_driver(BUILD, self.root)

    def test_bin_mutation_rejected(self):
        (self.folder / "driver.bin").write_bytes(b"\xff" + DRIVER[1:])
        with self.assertRaisesRegex(ValueError, "BIN"):
            load_driver(BUILD, self.root)

    def test_srec_address_or_payload_mismatch(self):
        for changed in (srec(DRIVER, base=DRIVER_BASE + 1), srec(DRIVER, entry=DRIVER_BASE),
                        srec(DRIVER[:-1]), srec(b"\xff" + DRIVER[1:])):
            with self.subTest(changed=changed[:36]):
                (self.folder / "driver.srec").write_text(changed, encoding="ascii")
                with self.assertRaisesRegex(ValueError, "SREC"):
                    load_driver(BUILD, self.root)

    def test_catalog_rejects_ambiguous_binding(self):
        wrong = "0" * 56
        if self.digest[8:] == wrong:
            wrong = "1" * 56
        for entry in (dict(self.entry), {"boot_build_id": "deadbeef", "driver_sha256": self.digest[:8] + wrong}):
            with self.subTest(entry=entry):
                self.catalog["entries"] = [self.entry, entry]
                self.write_metadata()
                with self.assertRaises(ValueError):
                    load_driver(BUILD, self.root)

    def test_catalog_rejects_redirected_root(self):
        # Windows junctions and symlinks resolve to a different absolute root.
        alias = self.root / "redirected"
        with patch("driver_catalog.Path.resolve", return_value=self.root):
            with self.assertRaisesRegex(ValueError, "根目录被重定向"):
                load_driver(BUILD, alias)

    def test_catalog_rejects_path_instead_of_digest(self):
        self.entry["driver_sha256"] = "../../external"
        self.write_metadata()
        with self.assertRaisesRegex(ValueError, "格式"):
            load_driver(BUILD, self.root)

    def test_v2_app_and_boot_to_same_single_app_flow(self):
        for starts_in_app in (True, False):
            with self.subTest(starts_in_app=starts_in_app):
                ecu = SimulatedV2(starts_in_app, self.app_build)
                result = self.transfer(ecu)
                self.assertEqual(result.app, image_identity(self.image))
                self.assertEqual(result.boot.build_id, BUILD)
                self.assertEqual(self.addresses(ecu), [DRIVER_BASE, APP_START])
                self.assertEqual(ecu.driver, DRIVER)
                self.assertEqual(ecu.data, self.image.data)
                self.assertLess(ecu.calls.index(b"\x22\xf1\xa1"),
                                next(i for i, pdu in enumerate(ecu.calls) if pdu[0] == 0x34))
                self.assertIn(b"\x11\x01", ecu.calls)

    def test_unknown_boot_rejected_before_session_change(self):
        ecu = SimulatedV2(True, self.app_build)
        ecu.boot_build = b"\x00\x00\x00\x00"
        with self.assertRaisesRegex(ValueError, "无已批准"):
            self.transfer(ecu)
        self.assertNotIn(b"\x10\x02", ecu.calls)
        self.assertEqual(self.addresses(ecu), [])

    def test_boot_with_closed_gate_unchanged(self):
        ecu = SimulatedV2(False, self.app_build)
        ecu.gate = False
        with self.assertRaisesRegex(ValueError, "未授予"):
            self.transfer(ecu)
        self.assertNotIn(b"\x10\x02", ecu.calls)
        self.assertEqual(self.addresses(ecu), [])

    def test_bad_or_unknown_capability_never_requests_download(self):
        for capability in (b"\x01" + sha256(DRIVER).digest()[:4], b"\x02xxxx"):
            with self.subTest(capability=capability):
                ecu = SimulatedV2(True, self.app_build)
                ecu.capability = capability
                with self.assertRaisesRegex(ValueError, "不匹配"):
                    self.transfer(ecu)
                self.assertEqual(self.addresses(ecu), [])

    def test_missing_capability_never_requests_download(self):
        ecu = SimulatedV2(True, self.app_build)
        ecu.capability = None
        with self.assertRaises(NegativeResponseException) as caught:
            self.transfer(ecu)
        self.assertEqual(caught.exception.response.code, 0x31)
        self.assertEqual(self.addresses(ecu), [])

    def test_changed_boot_build_after_handoff(self):
        ecu = SimulatedV2(True, self.app_build)
        ecu.changed_boot_build = b"xxxx"
        with self.assertRaisesRegex(ValueError, "Boot 构建"):
            self.transfer(ecu)
        self.assertEqual(self.addresses(ecu), [])

    def test_v2_never_uses_v1_after_handoff(self):
        ecu = SimulatedV2(True, self.app_build)
        ecu.boot_major = 1
        with self.assertRaisesRegex(ValueError, "匹配的编程会话"):
            self.transfer(ecu)
        self.assertEqual(self.addresses(ecu), [])

    def test_explicit_recovery_from_boot_wait_sends_one_session_request(self):
        ecu = SimulatedV2(False, self.app_build)
        result = self.transfer(ecu, recovery=True)
        self.assertEqual(result.app, image_identity(self.image))
        self.assertEqual(ecu.calls[0], b"\x10\x02")
        self.assertEqual(ecu.calls.count(b"\x10\x02"), 1)
        self.assertEqual(self.addresses(ecu), [DRIVER_BASE, APP_START])

    def test_recovery_empty_catalog_never_opens_session(self):
        self.catalog["entries"] = []
        self.write_metadata()
        ecu = SimulatedV2(False, self.app_build)
        with self.assertRaisesRegex(ValueError, "未发送恢复请求"):
            self.transfer(ecu, recovery=True)
        self.assertEqual(ecu.calls, [])

    def test_recovery_rejects_unknown_or_v1_boot_before_ram_download(self):
        for major, build in ((1, BUILD), (2, b"xxxx")):
            with self.subTest(major=major, build=build):
                ecu = SimulatedV2(False, self.app_build)
                ecu.boot_major = major
                ecu.boot_build = build
                with self.assertRaises(ValueError):
                    self.transfer(ecu, recovery=True)
                self.assertEqual(ecu.calls.count(b"\x10\x02"), 1)
                self.assertEqual(self.addresses(ecu), [])

    def test_recovery_timeout_does_not_retry(self):
        ecu = Mock()
        ecu.request.return_value = []
        with self.assertRaises(TimeoutException):
            self.transfer(ecu, recovery=True)
        ecu.request.assert_called_once_with(b"\x10\x02")

    def test_no_erase_after_driver_failure_or_lost_gate(self):
        for failure, expected in (("fail_driver", NegativeResponseException),
                                  ("drop_gate_after_driver", ValueError)):
            with self.subTest(failure=failure):
                ecu = SimulatedV2(True, self.app_build)
                setattr(ecu, failure, True)
                with self.assertRaises(expected):
                    self.transfer(ecu)
                self.assertEqual(self.addresses(ecu), [DRIVER_BASE])
                self.assertNotIn(b"\x11\x01", ecu.calls)


if __name__ == "__main__":
    unittest.main()
