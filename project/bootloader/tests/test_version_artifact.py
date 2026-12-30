"""Host-only verification of generated/linked version bytes and placement."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/prj/build"))
from check_targets import APP_BASE
from version_artifact import layout, make_record, verify_record

SOURCE = {"snapshot_sha256": "12" * 32, "version_header_sha256": "34" * 32}
COMPILER = b"test fixture, not an AC6 measurement"


def hex_record(address, kind, data=b""):
    raw = bytes([len(data)]) + address.to_bytes(2, "big") + bytes([kind]) + data
    return ":" + (raw + bytes([-sum(raw) & 0xff])).hex().upper() + "\n"


class VersionArtifact(unittest.TestCase):
    def test_generation(self):
        boot = make_record("bootloader", SOURCE, COMPILER)
        app = make_record("app", SOURCE, COMPILER)
        with self.assertRaises(ValueError):
            make_record("boot_bench", SOURCE, COMPILER)
        self.assertEqual(len(app), 48)
        self.assertEqual(app, make_record("app", SOURCE, COMPILER))
        self.assertEqual((boot[6], app[6]), (0xb0, 0xa0))
        self.assertNotEqual(app[12:44], boot[12:44])
        for item in (boot, app):
            self.assertEqual(int.from_bytes(item[44:], "little"), zlib.crc32(item[:44]))
        self.assertNotEqual(app, make_record("app", SOURCE, b"different compiler"))
        modified = dict(SOURCE, snapshot_sha256="56"*32)
        self.assertNotEqual(app, make_record("app", modified, COMPILER))

    def test_fixed_region(self):
        with tempfile.TemporaryDirectory() as temp:
            prefix = Path(temp) / "app"
            offset, reserved, _ = layout()
            app = make_record("app", SOURCE, COMPILER)

            def fixture(record, region_size=48, start=None):
                if start is None:
                    start = offset + reserved
                prefix.with_suffix(".hex").write_text(
                    hex_record(0, 4, (APP_BASE >> 16).to_bytes(2, "big")) +
                    hex_record(0, 0, struct.pack("<II", 0x2000F000, APP_BASE+start+1)) +
                    hex_record(offset, 0, record) +
                    hex_record(offset+reserved, 0, b"\x11\x22") + hex_record(0, 1))
                base = APP_BASE + offset
                prefix.with_suffix(".map").write_text(
                    f"Execution Region VERSION_ROM (Exec base: {base:#x}, Load base: {base:#x}, "
                    f"Size: {region_size:#x}, Max: {reserved:#x}\n"
                    f"    ufm_version_record {base:#x} Data 48\n")

            fixture(app)
            self.assertEqual(verify_record(prefix, "app", app), app)
            fixture(app, region_size=47)
            with self.assertRaises(ValueError):
                verify_record(prefix, "app")
            fixture(app, start=offset)
            with self.assertRaises(ValueError):
                verify_record(prefix, "app")
            fixture(make_record("bootloader", SOURCE, COMPILER))
            with self.assertRaises(ValueError):
                verify_record(prefix, "app")
            fixture(app[:-1] + bytes([app[-1] ^ 1]))
            with self.assertRaises(ValueError):
                verify_record(prefix, "app")
            fixture(app)
            with self.assertRaises(ValueError):
                verify_record(prefix, "app", bytes(48))


if __name__ == "__main__":
    unittest.main(verbosity=2)
