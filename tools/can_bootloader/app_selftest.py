"""U8 单文件流程。测试只使用内存 ECU 和临时文件。"""
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event
from unittest.mock import Mock, patch
import unittest
import struct
import zlib

from app_upgrade import BOOT_ID, image_identity, load_app, upgrade
from boot_protocol import BuildIdentity, IdentityReport, Status, Cancelled
from main import BootWindow, QMessageBox
from upgrade_selftest import record, QT_APP


def file_text():
    vector = struct.pack("<II", 0x2000F000, 0x10441)
    body = b"UFVR" + bytes([1, 48, 0xA0, 0, 1, 0, 0, 0]) + bytes(range(32))
    version = body + struct.pack("<I", zlib.crc32(body))
    return (record("3", 0x10000, vector) + record("3", 0x10400, version)
            + record("3", 0x10440, bytes([0, 191])) + record("7", 0x10441))


class AppTest(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "app.srec"
        self.path.write_text(file_text())
        self.image, _ = load_app(self.path, True)
        self.expected = image_identity(self.image)
        self.boot = BuildIdentity((1, 0, 0), BOOT_ID)
        self.app = IdentityReport(Status(0xA0, (1, 0, 0)), self.boot, self.expected)
        self.client = Mock()
        self.cancel = Mock()
        self.cancel.is_set.return_value = False
        self.cancel.wait.return_value = False

    def test_file(self):
        self.assertEqual(self.expected.build_id, bytes(range(4)))
        self.path.with_name("manifest.json").write_text("{}")
        with self.assertRaises(ValueError):
            load_app(self.path, True)

    def test_record_crc(self):
        bad = bytearray(self.image.data)
        bad[0x40C] ^= 1
        with self.assertRaisesRegex(ValueError, "CRC"):
            image_identity(type(self.image)(bytes(bad)))

    def test_role_selection_and_reset(self):
        for role in [0xA0, 0xB0]:
            start = IdentityReport(Status(role, (1, 0, 0), True, False, 0),
                                   self.boot, self.expected)
            self.client.query_identity.side_effect = [start, self.app]
            result = upgrade(self.client, self.image, print, self.cancel)
            self.assertEqual(result, self.app)
            self.assertEqual(self.client.download.call_args.kwargs,
                             dict(from_app=role == 0xA0, reset_after=True))

    def test_closed_boot(self):
        for gate, state in [(False, 0), (True, 3)]:
            status = Status(0xB0, (1, 0, 0), gate, False, state)
            self.client.query_identity.return_value = IdentityReport(status, self.boot, self.expected)
            with self.assertRaises(ValueError):
                upgrade(self.client, self.image, print, self.cancel)
        self.client.download.assert_not_called()

    def test_unknown_direct_v1_boot_never_downloads(self):
        for build_id in (None, bytes.fromhex("deadbeef")):
            with self.subTest(build_id=build_id):
                status = Status(0xB0, (1, 0, 0), True, False, 0)
                identity = BuildIdentity((1, 0, 0), build_id)
                self.client.query_identity.return_value = IdentityReport(status, identity, self.expected)
                with self.assertRaisesRegex(ValueError, "未请求擦除"):
                    upgrade(self.client, self.image, print, self.cancel)
        self.client.download.assert_not_called()

    def test_wrong_boot(self):
        self.client.query_identity.return_value = IdentityReport(self.app.status, self.expected, self.boot)
        with self.assertRaises(ValueError):
            upgrade(self.client, self.image, print, self.cancel)
        self.client.download.assert_not_called()

    def test_wrong_after_reset(self):
        wrong = IdentityReport(self.app.status, self.boot, self.boot)
        self.client.query_identity.side_effect = [self.app, wrong]
        with self.assertRaisesRegex(ValueError, "复位后"):
            upgrade(self.client, self.image, print, self.cancel)
        self.client.download.assert_called_once()

    def test_cancel(self):
        self.client.query_identity.return_value = self.app
        cancel = Event()
        cancel.set()
        with self.assertRaises(Cancelled):
            upgrade(self.client, self.image, print, cancel)
        self.client.download.assert_not_called()

    def test_confirmation_declined(self):
        window = BootWindow()
        window.mode.setCurrentIndex(1)
        window.app_path.setText(str(self.path))
        self.assertFalse(window.write.isEnabled())
        window.confirmed.setChecked(True)
        with patch.object(QMessageBox, "question", return_value=QMessageBox.No), patch("main.real_bus") as bus:
            window.write.click()
            self.assertIn("已取消", window.stage.text())
            self.assertIsNone(window.worker)
            bus.assert_not_called()
        window.close()
