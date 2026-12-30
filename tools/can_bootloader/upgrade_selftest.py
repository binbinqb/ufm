"""Stage-one upgrade page regression; safe virtual CAN only. Author: binbina."""

import json
from pathlib import Path
import re
from struct import pack
from tempfile import TemporaryDirectory
from threading import Event
import unittest
from unittest.mock import patch

from PySide6.QtWidgets import QApplication
from boot_protocol import BootClient, Guard, Cancelled, session
from firmware_image import FirmwareImage
from main import BootWindow, Operation, TraceBuffer, preflight
from product_profiles import load_profiles
from simulation import SimulatedEcu, virtual_peer
from srecord_image import SRecordImage

QT_APP = QApplication.instance() or QApplication([])


def record(kind: str, address: int, data: bytes = b"", width: int = 4) -> str:
    raw = bytes([width + len(data) + 1]) + address.to_bytes(width, "big") + data
    return "S" + kind + (raw + bytes([~sum(raw) & 255])).hex().upper() + "\n"


VECTOR = record("3", 0x10000, pack("<II", 0x2000F000, 0x10401))
CODE = record("3", 0x10400, b"\x00\xbf")
END = record("7", 0x10401)
APP = VECTOR + CODE + record("5", 2, width=2) + END
DRIVER = record("3", 0x20000000, b"\x00\xbf") + record("7", 0x20000001)


class SRecords(unittest.TestCase):
    def test_format_and_app(self):
        driver = SRecordImage.parse(DRIVER)
        self.assertEqual(driver.size, 2)
        self.assertEqual(driver.start, 0x20000000)
        app = FirmwareImage.from_srecord(SRecordImage.parse(APP))
        self.assertEqual(len(app.data), 0x408)
        self.assertEqual(app.data[8:0x400], b"\xff" * (0x400 - 8))

    def test_srec_errors(self):
        for invalid in (
            VECTOR + CODE,
            VECTOR + CODE + END + CODE,
            VECTOR + CODE + CODE + END,
            VECTOR + CODE + record("5", 3, width=2) + END,
            VECTOR + CODE + record("8", 0, width=3),
            VECTOR[:-3] + "00\n" + CODE + END,
            record("3", 0xffffffff, b"\x01\x02") + record("7", 0),
        ):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                SRecordImage.parse(invalid)

    def test_app_errors(self):
        for invalid in (
            record("3", 0x10000, pack("<II", 0x2000F000, 0x401)) + CODE + END,
            VECTOR + record("3", 0x10401, b"\xbf") + END,
            VECTOR + CODE + record("3", 0xEF800, b"\x01") + END,
            VECTOR + CODE + record("7", 0x10500),
            DRIVER,
        ):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                FirmwareImage.from_srecord(SRecordImage.parse(invalid))

    def test_dual_preflight(self):
        with TemporaryDirectory() as directory:
            driver, app = Path(directory, "driver.srec"), Path(directory, "app.srec")
            driver.write_text(DRIVER, encoding="ascii")
            app.write_text(APP, encoding="ascii")
            self.assertEqual(preflight(str(driver), str(app))[0].size, 2)
            with self.assertRaises(ValueError):
                preflight(str(app), str(app))
            driver.write_text(APP, encoding="ascii")
            with self.assertRaises(ValueError):
                preflight(str(driver), str(app))
            driver.write_text("S30600000000", encoding="ascii")
            with self.assertRaises(ValueError):
                preflight(str(driver), str(app))


class ProfilesAndUi(unittest.TestCase):
    def test_profiles(self):
        profiles = load_profiles()
        self.assertTrue(profiles[0].real_query_allowed)
        self.assertFalse(profiles[1].real_query_allowed)
        self.assertNotEqual(profiles[0].tx_id, profiles[1].tx_id)
        self.assertNotEqual(profiles[0].bitrate, profiles[1].bitrate)

    def test_bad_profile(self):
        with TemporaryDirectory() as directory:
            path = Path(directory, "products.json")
            bad = {"product_name": "x", "tx_id": "0x800", "rx_id": 2, "bitrate": 500000, "simulation_only": True}
            path.write_text(json.dumps({"products":[bad]}))
            with self.assertRaises(ValueError):
                load_profiles(path)
            bad["tx_id"] = 1
            bad["simulation_only"] = False
            path.write_text(json.dumps({"products":[bad]}))
            with self.assertRaises(ValueError):
                load_profiles(path)

    def test_two_profile_real_virtual_frames(self):
        for profile in load_profiles():
            ecu = SimulatedEcu()
            lines = []
            with virtual_peer(ecu.request, tx_id=profile.tx_id, rx_id=profile.rx_id) as bus:
                with session(bus, Event(), tx_id=profile.tx_id, rx_id=profile.rx_id, trace=lines.append) as client:
                    client.download(FirmwareImage.from_srecord(SRecordImage.parse(APP)))
            self.assertTrue(ecu.valid)
            self.assertTrue(any(f"CAN_TX ID=0x{profile.tx_id:03X} DLC=8 03 22 F1 89" in line for line in lines))
            self.assertTrue(any(f"CAN_RX ID=0x{profile.rx_id:03X} DLC=8 07 62 F1 89" in line for line in lines))
            for line in lines:
                self.assertRegex(line, r"^\[\d\d:\d\d:\d\d\.\d{3}\] (?:CAN_TX|rx_ts=\d+\.\d{6} CAN_RX) ID=0x[0-9A-F]{3} DLC=8(?: [0-9A-F]{2}){8}$")

    def test_no_real_update(self):
        profiles = load_profiles()
        image = FirmwareImage.from_srecord(SRecordImage.parse(APP))
        for profile, confirmed in ((profiles[0], True), (profiles[1], True), (profiles[0], False)):
            op = Operation(profile, True, confirmed, 0, SimulatedEcu(), image, TraceBuffer())
            errors = []
            op.error.connect(errors.append)
            with patch("main.real_bus", side_effect=AssertionError("physical CAN call")) as real:
                op.run()
                real.assert_not_called()
            self.assertTrue(errors)
        class NullClient:
            def read_data_by_identifier(self, *args):
                self.fail("unexpected request")
        with self.assertRaises(RuntimeError):
            BootClient(NullClient(), Guard(Event())).download(image)

    def test_readiness_and_trace_buffer(self):
        window = BootWindow()
        window.smoke()
        window.close()
        trace = TraceBuffer(limit=2)
        for value in ("one", "two", "three"):
            trace.push(value)
        lines = trace.drain()
        self.assertIn("1", lines[0])
        self.assertEqual(lines[1:], ["two", "three"])

    def test_cancel_virtual_upgrade(self):
        profile = load_profiles()[1]
        ecu, event = SimulatedEcu(), Event()
        with virtual_peer(ecu.request, tx_id=profile.tx_id, rx_id=profile.rx_id) as bus:
            with session(bus, event, tx_id=profile.tx_id, rx_id=profile.rx_id) as client:
                with self.assertRaises(Cancelled):
                    client.download(FirmwareImage.from_srecord(SRecordImage.parse(APP)),
                                    lambda progress: event.set() if progress.accepted else None)
        self.assertEqual(len(ecu.data), 256)
        self.assertFalse(ecu.valid)


if __name__ == "__main__":
    unittest.main(verbosity=2)
