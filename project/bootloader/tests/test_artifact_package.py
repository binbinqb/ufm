"""Host-only regression for canonical image artifacts and build-hook failure gates."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import subprocess
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/prj/build"))
from artifact_package import package, verify_manifest, prove_axf
from build_hooks import after, before, paths, source_identity
from check_targets import APP_BASE, META_BASE, APP_REQUIRED, BOOT_REQUIRED, payload

SOURCE = {"commit": "a" * 40, "snapshot_sha256": "b" * 64,
          "version_header_sha256": "c" * 64, "dirty": True}


def hex_record(address, kind, data=b""):
    raw = bytes([len(data)]) + address.to_bytes(2, "big") + bytes([kind]) + data
    return ":" + (raw + bytes([-sum(raw) & 0xff])).hex().upper() + "\n"


def candidate_hex(base, entry=True, role="app"):
    # A host fixture, never a real ARM/Keil executable.
    lo = base & 0xffff
    return (hex_record(0, 4, (base >> 16).to_bytes(2, "big")) +
            hex_record(lo, 0, struct.pack("<II", 0x2000F000, base+0x401)) +
            (hex_record(lo+0x400, 0, b"\x01\x02\x03") if entry else "") +
            hex_record(lo+0x410, 0, b"\x44") +
            hex_record(0, 1))


def fixture(directory, target="app", bad_symbol=False):
    prefix = directory / target
    base, end = (APP_BASE, META_BASE) if target == "app" else (0, APP_BASE)
    prefix.with_suffix(".hex").write_text(candidate_hex(base), encoding="ascii")
    symbols = list(APP_REQUIRED)
    if target == "bootloader":
        symbols = list(BOOT_REQUIRED)
    if bad_symbol:
        symbols.append("FlashDrv_EraseSector")
    prefix.with_suffix(".map").write_text(
        f"Load Region LR_SLOT (Base: {base:#x}, Size: 0x411, Max: {end-base:#x}\n"
        "Execution Region BOOT_HANDOFF (Exec base: 0x1fff03f8, Size: 0x8)\n"
        "Execution Region VECTOR_ROM\n" +
        "".join(f"    {s} 0x1234 Thumb Code\n" for s in symbols), encoding="ascii")
    prefix.with_suffix(".axf").write_bytes(b"HOST FIXTURE, NOT AN AXF")
    return prefix


class Artifacts(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.prefix = fixture(self.root)
        self.out = self.root / "artifact"
        self.proof = patch("artifact_package.prove_axf")
        self.proof.start()
        self.addCleanup(self.proof.stop)

    def tearDown(self):
        self.tmp.cleanup()

    def test_roundtrip_and_repeat(self):
        package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
        first = [(self.out / name).read_bytes() for name in ("app.bin", "app.srec", "manifest.json")]
        package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
        self.assertEqual(first, [(self.out / name).read_bytes()
                                 for name in ("app.bin", "app.srec", "manifest.json")])
        result = verify_manifest(self.out / "manifest.json", "app")
        self.assertFalse(result["execution_authorized"])
        self.assertEqual(first[0][8:0x400], b"\xff" * (0x400-8))
        self.assertEqual(len(first[0]) % 8, 0)

    def test_v3_custom_project_keeps_release_role_filenames(self):
        # Keil's raw files bear the product name; the existing APP release
        # reader requires app.bin and app.srec regardless of that name.
        prefix = self.root / "CustomProduct"
        for ext in (".hex", ".map", ".axf"):
            self.prefix.with_suffix(ext).rename(prefix.with_suffix(ext))
        package(prefix, self.out, "app", SOURCE, Path("mock-fromelf"), modern=True)
        doc = verify_manifest(self.out / "manifest.json", "app")
        self.assertEqual(doc["files"]["srec"]["name"], "app.srec")
        self.assertEqual(doc["files"]["bin"]["name"], "app.bin")
        self.assertFalse((self.out / "CustomProduct.srec").exists())
        self.assertFalse((self.out / "CustomProduct.bin").exists())
        with patch.object(sys, "path", [str(Path(__file__).resolve().parents[3] / "tools/can_bootloader"), *sys.path]):
            from release_manifest import verify_app_manifest
            verified = verify_app_manifest(self.out / "manifest.json", self.out / "app.srec")
        self.assertEqual(verified.image.data, (self.out / "app.bin").read_bytes())

    def test_mutated_srec_or_bin(self):
        for ext in ("srec", "bin"):
            package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
            path = self.out / f"app.{ext}"
            path.write_bytes(path.read_bytes()+b"x")
            with self.assertRaises(ValueError):
                verify_manifest(self.out / "manifest.json", "app")

    def test_wrong_role_and_manifest_claim(self):
        prefix = fixture(self.root, "bootloader")
        # The synthetic MAP has no executable RAM section. Test its role only.
        with patch("check_targets.subprocess.check_output", return_value=b""), patch("check_targets.check_ram") as check:
            package(prefix, self.out, "bootloader", SOURCE, Path("mock-fromelf"))
            self.assertTrue(check.call_args.args[2])
        boot_manifest = self.out / "boot-verification.json"
        self.assertFalse(verify_manifest(boot_manifest, "boot-engineering")["execution_authorized"])
        with self.assertRaises(ValueError):
            verify_manifest(boot_manifest, "boot-manufacturing")
        with self.assertRaises(ValueError):
            verify_manifest(boot_manifest, "app")
        # The former raw Boot dispatcher cannot coexist with the shared one.
        with prefix.with_suffix(".map").open("a", encoding="ascii") as stream:
            stream.write("    boot_protocol_request 0x1234 Thumb Code\n")
        with self.assertRaisesRegex(ValueError, "unexpected role symbol"):
            package(prefix, self.out, "bootloader", SOURCE, Path("mock-fromelf"))
        self.assertFalse(boot_manifest.exists())
        package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
        manifest = self.out / "manifest.json"
        doc = json.loads(manifest.read_text())
        doc["execution_authorized"] = True
        manifest.write_text(json.dumps(doc))
        with self.assertRaises(ValueError):
            verify_manifest(manifest, "app")

    def test_ambiguous_manifest(self):
        package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
        manifest = self.out / "manifest.json"
        doc = manifest.read_text()
        manifest.write_text(doc.replace('"role": "app"', '"role": "app", "role": "app"'))
        with self.assertRaises(ValueError):
            verify_manifest(manifest, "app")
        manifest.write_text(doc.replace('"role": "app"', '"role": "app", "authenticated": true'))
        with self.assertRaises(ValueError):
            verify_manifest(manifest, "app")

    def test_no_metadata_or_flash_driver(self):
        with self.assertRaises(ValueError):
            package(self.prefix, self.out, "boot_bench", SOURCE, Path("mock-fromelf"))
        text = candidate_hex(APP_BASE)
        before_eof = text.rsplit(":", 1)[0]
        outside = hex_record(0, 4, (META_BASE >> 16).to_bytes(2, "big"))
        self.prefix.with_suffix(".hex").write_text(
            before_eof + outside + hex_record(META_BASE & 0xffff, 0, b"X") + hex_record(0, 1))
        with self.assertRaises(ValueError):
            package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
        self.assertFalse((self.out / "manifest.json").exists())

    def test_invalid_hex_does_not_leave_previous_candidate(self):
        valid = candidate_hex(APP_BASE)
        lines = valid.splitlines(keepends=True)
        cases = [candidate_hex(APP_BASE, False), "".join(lines[:-1]),
                 lines[0]+lines[1]+lines[1]+"".join(lines[2:]),
                 lines[0][:-3]+"00\n"+"".join(lines[1:]), valid+hex_record(0, 1)]
        for text in cases:
            self.prefix.with_suffix(".hex").write_text(valid)
            package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
            self.prefix.with_suffix(".hex").write_text(text)
            with self.assertRaises(ValueError):
                package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
            self.assertFalse((self.out / "manifest.json").exists())

    def test_wrong_map_load_extent(self):
        m = self.prefix.with_suffix(".map")
        original = m.read_text()
        for fake in ("0x8", "0x418"):
            m.write_text(original.replace("Size: 0x411", "Size: " + fake))
            with self.assertRaisesRegex(ValueError, "MAP/HEX load extent mismatch"):
                package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
            self.assertFalse((self.out / "manifest.json").exists())

    def test_version_proof_required_if_expected(self):
        with self.assertRaisesRegex(ValueError, "bad linked version header"):
            package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"),
                    expected_version=bytes(48))
        self.assertFalse((self.out / "manifest.json").exists())

    def test_reject_programming_path(self):
        fixture(self.root, bad_symbol=True)
        with self.assertRaises(ValueError):
            package(self.prefix, self.out, "app", SOURCE, Path("mock-fromelf"))
        self.assertFalse((self.out / "manifest.json").exists())

    def test_before_failure_invalidates(self):
        directory, _, out = paths(self.root, "app")
        out.mkdir(parents=True)
        old = out / "manifest.json"
        old.write_text("{}")
        with patch("build_hooks.subprocess.run", side_effect=RuntimeError("prebuild failed")):
            with self.assertRaises(RuntimeError):
                before(self.root, "app")
        self.assertFalse(old.exists())
        self.assertFalse((directory / ".build_attempt.json").exists())

    def test_axf_reexport_mismatch(self):
        tool = self.root / "fromelf"
        tool.write_bytes(b"mock")
        def export(args, check):
            Path(args[args.index("--output") + 1]).write_bytes(b"wrong HEX")
        with patch("artifact_package.subprocess.run", side_effect=export):
            with self.assertRaisesRegex(ValueError, "AXF/HEX mismatch"):
                prove_axf(self.prefix, tool)

    def test_actual_source_identity_hidden_edit(self):
        git = lambda *args: subprocess.run(["git", *args], cwd=self.root, check=True,
                                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        git("init")
        path = self.root / "source.c"
        path.write_bytes(b"int source;\n")
        git("add", "source.c")
        git("-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit", "-m", "fixture")
        original = source_identity(self.root)
        path.write_bytes(b"int ordinary_change;\n")
        ordinary = source_identity(self.root)
        self.assertNotEqual(original["snapshot_sha256"], ordinary["snapshot_sha256"])
        path.write_bytes(b"int source;\n")
        git("update-index", "--assume-unchanged", "source.c")
        path.write_bytes(b"int hidden;\n")
        hidden = source_identity(self.root)
        self.assertNotEqual(original["snapshot_sha256"], hidden["snapshot_sha256"])
        self.assertTrue(hidden["dirty"])
        git("update-index","--no-assume-unchanged","source.c")
        git("update-index","--skip-worktree","source.c")
        path.write_bytes(b"int hidden_again;\n")
        skipped = source_identity(self.root)
        self.assertNotEqual(hidden["snapshot_sha256"], skipped["snapshot_sha256"])
        self.assertTrue(skipped["dirty"])

    def test_after_stale_input(self):
        directory, _, out = paths(self.root, "app")
        out.mkdir(parents=True)
        fixture(directory)
        old = out / "manifest.json"
        old.write_text("{}")
        (directory / ".build_attempt.json").write_text(
            json.dumps({"target":"app", "project":"app", "started_ns":10**30,
                        "source":SOURCE, "toolchain":{"mock":"value"}}))
        with patch("build_hooks.toolchain_identity", return_value={"mock":"value"}):
            with self.assertRaisesRegex(ValueError, "missing or stale linked input"):
                after(self.root, "app", Path("mock-fromelf"), "app", {})
        self.assertFalse(old.exists())
        self.assertFalse((directory / ".build_attempt.json").exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
