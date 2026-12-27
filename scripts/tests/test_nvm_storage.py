"""Run storage fault-path regressions without a board or real flash."""
from pathlib import Path
from hashlib import sha256
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
NVM = ROOT / "src/mid/nvm"
def prepare_host_flash(tmp):
    """Use the production checked API, replacing only platform setup and physical effects."""
    (tmp / "ulp").mkdir(exist_ok=True)
    (tmp / "ulp/sys.h").write_text("#pragma once\n#define CONFIG_CPU_CVM0146 1\n", encoding="ascii")


def legacy_gap_image():
    """Captured from the old FEE after it acknowledged C past B's blank index."""
    image = bytearray([0xff] * 2048)
    marker = bytes.fromhex("5a0100ca5a0100ca5a02001e5a02001e5a0300525a0300525a0400ab5a0400ab") + bytes(32)
    image[0:64] = image[960:1024] = marker
    for offset, value, crc in [(64, b"A", 0xfb), (88, b"B", 0xc6), (112, b"C", 0x26)]:
        image[offset:offset + 24] = value * 16 + bytes([crc]) + bytes(7)
    image[944:960] = bytes.fromhex("aaaaaaaa100000004000011056000000")
    image[912:928] = bytes.fromhex("aaaaaaaa100000007000011039000000")
    assert sha256(image).hexdigest() == "d5b881b1d326111b373832809e463aa12f1bd70b84cd31f5ad9c91c22088bd1a"
    return image


class NvmStorage(unittest.TestCase):
    def test_storage(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            prepare_host_flash(tmp)
            exe = tmp / "nvm-test.exe"
            sources = ["nvm.c", "nvm_block.c", "ufm_nvm_queue.c", "nvm_statemachine.c",
                       "fee/fee.c", "fee/fee_initialization.c"]
            subprocess.run([
                "gcc", "-std=gnu11", "-O0", "-Werror=implicit-function-declaration",
                "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast",
                "-I", str(tmp), "-I", str(ROOT / "src/include"), "-I", str(NVM), str(ROOT / "scripts/tests/nvm_storage.c"),
                *(str(NVM / source) for source in sources), "-o", str(exe),
            ], cwd=tmp, check=True)

            for case in ("contract", "good", "payload", "crc", "readback", "no_crc",
                         "marker0", "marker1", "marker2", "marker3",
                         "spare0", "spare1", "spare2", "spare3", "backup_recovery"):
                with self.subTest(case=case):
                    subprocess.run([str(exe), case], cwd=tmp, check=True, timeout=5)

            # A different process reloads only the two simulated sectors, never the original C globals.
            def run(*args):
                subprocess.run([exe, *args], cwd=tmp, check=True, timeout=5)

            for case, after_restart in (("write-ok", "B"), ("write-data", "A"),
                                        ("write-index", "A"), ("refuse-submit", "A"),
                                        ("fee-unavailable", "A"), ("busy-to-error", "A"),
                                        ("pending-write-error", "A"), ("before-read-error", "B"),
                                        ("pending-read-error", "B"), ("read-io", "B"), ("read-crc", "B")):
                with self.subTest(immediate=case):
                    image = tmp / (case + ".bin")
                    run(case, image)
                    run("restart", image, after_restart)


            interleaved = tmp / "interleaved.bin"
            run("pair-write", interleaved)
            run("pair-restart", interleaved)
            for case in ("index-ok", "index-blank", "index-torn", "index-tail", "index-sparse", "index-late"):
                with self.subTest(index_chain=case):
                    after_b, after_c = tmp / (case + "-b.bin"), tmp / (case + "-c.bin")
                    run(case, after_b, after_c)
                    expected_b = "B" if case in ("index-ok", "index-late") else "A"
                    run("restart", after_b, expected_b)
                    expected = "C" if case == "index-ok" else expected_b
                    run("restart", after_c, expected)
                    if case in ("index-ok", "index-late"):
                        run("reopen", after_c, expected, tmp / "resumed.bin")
                        run("restart", tmp / "resumed.bin", "D")
                    else:
                        run("locked", after_c, expected, tmp / "locked.bin")
                        run("restart", tmp / "locked.bin", expected)

            for gaps in (1, 2, 4):
                old = legacy_gap_image()
                if gaps > 1:
                    hidden = 912 - (gaps - 1) * 16
                    old[hidden:hidden + 16] = old[912:928]
                    old[912:928] = bytes([0xff] * 16)
                legacy = tmp / f"old-{gaps}-gap.bin"
                legacy.write_bytes(old)
                run("restart", legacy, "A")
                run("locked", legacy, "A", tmp / "protected.bin")
                run("restart", tmp / "protected.bin", "A")
            # Isolate the hidden index itself: no orphan payload byte can trip the detector.
            old[88:136] = bytes([0xff] * 48)
            legacy.write_bytes(old)
            run("locked", legacy, "A", tmp / "protected.bin")

            # Same legacy capture as the single gap, except a single programmed index byte.
            # Old FEE could read C after this non-empty slot. Preserve that read, not append.
            torn = legacy_gap_image()
            torn[928] = 0xaa
            self.assertEqual(sha256(torn).hexdigest(),
                             "aba19fc0c8dfd406b88a7d653096a40d279e97dc139f3f231441103e7960d92e")
            legacy = tmp / "legacy-torn.bin"
            protected = tmp / "protected-torn.bin"
            legacy.write_bytes(torn)
            run("restart", legacy, "C")
            run("locked", legacy, "C", protected)
            self.assertEqual(protected.read_bytes(), torn)
            run("restart", protected, "C")

            clean = tmp / "clean-a.bin"
            clean.write_bytes(legacy_gap_image()[:88] + bytes([0xff] * (944 - 88)) + legacy_gap_image()[944:])
            run("probe-error", clean, "A", tmp / "protected.bin")
            run("reopen", clean, "A", tmp / "resumed.bin")
            run("restart", tmp / "resumed.bin", "D")
            run("clean-gc", tmp / "gc.bin")
            run("restart", tmp / "gc.bin", "G")
            stale = tmp / "stale.bin"
            run("stale-record", stale)
            run("restart", stale, "B")

            for kind in ("redundant", "dataset"):
                with self.subTest(gc_nvm_configuration=kind):
                    migrated = tmp / (kind + "-gc.bin")
                    run("gc-nvm-pair", kind, "write", migrated)
                    run("gc-nvm-pair", kind, "cold", migrated)
                    run("gc-nvm-pair", kind, "cold", migrated)

            run("fee-events")
            run("redundant-readback")
            pending, flushed = tmp / "before-flush.bin", tmp / "after-flush.bin"
            run("deferred", pending, flushed)
            run("restart", pending, "A")
            run("restart", flushed, "B")


if __name__ == "__main__":
    unittest.main()
