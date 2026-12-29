"""BL03 offline integrity and read-only identity regression. Author: binbina."""

import json
from hashlib import sha256
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event
import unittest

from boot_protocol import (
    BootClient, BuildIdentity, Guard, IdentityReport, Status, session,
)
from firmware_image import FirmwareImage
from main import BootWindow, preflight
from release_manifest import verify_app_manifest
from simulation import SimulatedEcu, virtual_peer
from upgrade_selftest import APP, DRIVER, QT_APP


def digest(data: bytes) -> str:
    return sha256(data).hexdigest()


def make_fixture(root: Path) -> tuple[Path, Path, dict]:
    srec = root / "app.srec"
    binary = root / "app.bin"
    manifest = root / "manifest.json"
    srec.write_bytes(APP.encode("ascii"))
    image = FirmwareImage.open(srec)
    binary.write_bytes(image.data)
    data = {
        "schema": "ufm-image-artifact-v1", "platform": "CVM0146-evb",
        "layout": "cvm0146-single-slot-v1", "role": "app", "target": "app", "execution_authorized": False,
        "source": {"commit": "a" * 40, "snapshot_sha256": "b" * 64, "dirty": False,
                   "version_header_sha256": "c" * 64},
        "inputs": {"hex_sha256": "1" * 64, "map_sha256": "2" * 64, "axf_sha256": "3" * 64},
        "payload": {"byte_length": len(image.data), "sha256": digest(image.data), "crc32": f"{image.crc:08x}"},
        "files": {"srec": {"name": srec.name, "sha256": digest(srec.read_bytes())},
                  "bin": {"name": binary.name, "sha256": digest(binary.read_bytes())}},
    }
    manifest.write_text(json.dumps(data), encoding="utf-8")
    return manifest, srec, data


class ManifestTests(unittest.TestCase):
    def test_valid_and_optional_preflight(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            manifest, app, data = make_fixture(root)
            driver = root / "driver.srec"
            driver.write_text(DRIVER, encoding="ascii")
            result = verify_app_manifest(manifest, app)
            self.assertEqual(result.commit, data["source"]["commit"])
            self.assertEqual(result.image.data, (root / "app.bin").read_bytes())
            self.assertEqual(preflight(str(driver), str(app), str(manifest)), preflight(str(driver), str(app)))

    def test_wrong_roles_and_fields(self):
        cases = [("role", "boot-manufacturing"), ("target", "bootloader"), ("execution_authorized", True),
                 ("execution_authorized", 0), ("platform", "other"),
                 ("schema", "unknown"), ("layout", "unknown")]
        for key, value in cases:
            with self.subTest(key=key, value=value), TemporaryDirectory() as directory:
                manifest, app, data = make_fixture(Path(directory))
                data[key] = value
                manifest.write_text(json.dumps(data), encoding="utf-8")
                with self.assertRaises(ValueError):
                    verify_app_manifest(manifest, app)

    def test_missing_target_and_unknown_field(self):
        for unknown in (False, True):
            with TemporaryDirectory() as directory:
                manifest, app, data = make_fixture(Path(directory))
                if unknown:
                    data["unknown"] = True
                else:
                    del data["target"]
                manifest.write_text(json.dumps(data), encoding="utf-8")
                with self.assertRaises(ValueError):
                    verify_app_manifest(manifest, app)

    def test_manifest_path_and_duplicate_keys(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            manifest, app, data = make_fixture(root)
            data["files"]["bin"]["name"] = "../app.bin"
            manifest.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(ValueError):
                verify_app_manifest(manifest, app)
            manifest, app, data = make_fixture(root)
            manifest.write_text(json.dumps(data).replace('"schema":', '"role":"app", "schema":'), encoding="utf-8")
            with self.assertRaises(ValueError):
                verify_app_manifest(manifest, app)

    def test_selected_srec_mismatch(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            manifest, app, _ = make_fixture(root)
            other = root / "other.srec"
            other.write_bytes(app.read_bytes())
            with self.assertRaises(ValueError):
                verify_app_manifest(manifest, other)

    def test_srec_raw_changed(self):
        with TemporaryDirectory() as directory:
            manifest, app, _ = make_fixture(Path(directory))
            app.write_bytes(app.read_bytes() + b"\n")
            with self.assertRaises(ValueError):
                verify_app_manifest(manifest, app)

    def test_binary_tamper_even_if_file_digest_updated(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            manifest, app, data = make_fixture(root)
            path = root / "app.bin"
            changed = bytearray(path.read_bytes())
            changed[-1] ^= 1
            path.write_bytes(changed)
            data["files"]["bin"]["sha256"] = digest(changed)
            manifest.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(ValueError):
                verify_app_manifest(manifest, app)

    def test_payload_crc_sha_length(self):
        for key, value in [("byte_length", True), ("byte_length", 1032 + 8),
                           ("sha256", "0" * 64), ("crc32", "0" * 8)]:
            with self.subTest(key=key), TemporaryDirectory() as directory:
                manifest, app, data = make_fixture(Path(directory))
                data["payload"][key] = value
                manifest.write_text(json.dumps(data), encoding="utf-8")
                with self.assertRaises(ValueError):
                    verify_app_manifest(manifest, app)

    def test_missing_bin(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            manifest, app, _ = make_fixture(root)
            (root / "app.bin").unlink()
            with self.assertRaises(OSError):
                verify_app_manifest(manifest, app)


class IdentityTests(unittest.TestCase):
    def test_old_evb_unavailable(self):
        ecu = SimulatedEcu()
        with virtual_peer(ecu.request) as bus, session(bus, Event()) as client:
            report = client.query_identity()
            self.assertEqual(report.status.version, (1, 0, 0))
            self.assertEqual(report.boot, BuildIdentity(None, None))
            self.assertEqual(report.app, BuildIdentity(None, None))

    def test_new_read_only_dids_exact_raw_order(self):
        ecu = SimulatedEcu()
        history = []
        records = {
            b"\x22\xf1\xb0": b"\x62\xf1\xb0\x01\x02\x03\x04",
            b"\x22\xf1\xb1": b"\x62\xf1\xb1\x01\x05\x06\x07",
            b"\x22\xf1\xb2": b"\x62\xf1\xb2\x12\x34\x56\x78",
            b"\x22\xf1\xb3": b"\x62\xf1\xb3\x90\xab\xcd\xef",
        }
        def handler(pdu):
            history.append(pdu)
            if pdu in records:
                return [records[pdu]]
            return ecu.request(pdu)
        for role in (False, True):
            ecu.running_app = role
            with virtual_peer(handler) as bus, session(bus, Event()) as client:
                report = client.query_identity()
            self.assertEqual(report.boot, BuildIdentity((2, 3, 4), b"\x12\x34\x56\x78"))
            self.assertEqual(report.app, BuildIdentity((5, 6, 7), b"\x90\xab\xcd\xef"))
            self.assertEqual(report.status.version, (1, 0, 0))
        self.assertTrue(all(pdu[0] == 0x22 for pdu in history))

    def test_partial_record_missing(self):
        ecu = SimulatedEcu()
        def handler(pdu):
            if pdu == b"\x22\xf1\xb0":
                return [b"\x62\xf1\xb0\x01\x02\x03\x04"]
            return ecu.request(pdu)
        with virtual_peer(handler) as bus, session(bus, Event()) as client:
            report = client.query_identity()
            self.assertEqual(report.boot, BuildIdentity((2, 3, 4), None))
            self.assertEqual(report.app, BuildIdentity(None, None))

    def test_wrong_version_format_wrong_did_truncated_and_nrc(self):
        ecu = SimulatedEcu()
        for response in (b"\x62\xf1\xb0\x02\x01\x02\x03", b"\x62\xf1\xb1\x01\x02\x03\x04",
                         b"\x62\xf1\xb0\x01", b"\x7f\x22\x22"):
            def handler(pdu):
                if pdu == b"\x22\xf1\xb0":
                    return [response]
                return ecu.request(pdu)
            with virtual_peer(handler) as bus, session(bus, Event()) as client:
                with self.assertRaises(Exception):
                    client.query_identity()
                with self.assertRaises(RuntimeError):
                    client.query()

    def test_ui_version_not_protocol_and_reset(self):
        window = BootWindow()
        window.show_status(IdentityReport(Status(0xB0, (1, 0, 0), True, True, 0),
                                          BuildIdentity((2, 3, 4), b"\x12\x34\x56\x78"),
                                          BuildIdentity(None, None)))
        self.assertIn("1.0.0", window.identity.text())
        self.assertIn("2.3.4", window.boot_version.text())
        self.assertIn("12345678", window.boot_version.text())
        self.assertIn("不可用", window.app_version.text())
        window.reset_sim()
        self.assertIn("未查询", window.boot_version.text())
        window.close()


if __name__ == "__main__":
    unittest.main(verbosity=2)
