"""Cut each real FEE migration mutation; mount retained V1 bytes in fresh processes."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FEE = ROOT / "src/mid/nvm/fee"
PAGE = 1024
ERASED = b"\xff" * PAGE


class FeeGcMedia(unittest.TestCase):
    def test_gc(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            exe = tmp / "gc.exe"
            def build(output, *defines):
                subprocess.run(["gcc", "-std=gnu11", "-O0", "-Werror=implicit-function-declaration",
                                "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast", *defines,
                                "-I", FEE, ROOT / "scripts/tests/fee_gc_media.c", FEE / "fee.c",
                                FEE / "fee_initialization.c", "-o", output], cwd=tmp, check=True)

            build(exe)

            def run(*args, expected=0):
                result = subprocess.run([exe, *map(str, args)], cwd=tmp, capture_output=True,
                                        text=True, timeout=5)
                self.assertEqual(result.returncode, expected, (args, result.stdout, result.stderr))
                return result.stdout

            def cold(image):
                retained = tmp / "second.bin"
                first = run("cold", image, retained)
                second = run("cold", retained)
                self.assertEqual(retained.read_bytes(), image.read_bytes(), "mount changed media")
                self.assertEqual(first, second, "a second process used a different source")
                self.assertIn("writes=0 erases=0", first)
                states = [int(code) for code in re.findall(r"k\d=(-?\d+):", first)]
                self.assertEqual(len(states), 5)
                self.assertFalse(any(code in (0, 5) for code in states[3:]), "empty key published")
                return sum(1 << i for i in range(3) if states[i] in (0, 5))

            source = tmp / "source.bin"
            snap = tmp / "cut.bin"
            run("seed", source)
            self.assertEqual(cold(source), 7)
            old = source.read_bytes()
            self.assertIn("source_erase=1 mixed=0", run("run", source, "gate", 999, snap))
            trace = run("run", source, "trace", 999, snap)
            self.assertIn("source_erase=1 mixed=0", trace)
            self.assertEqual(cold(snap), 7)
            commands = re.findall(r"^([WE]) (\d+) (\d+)(?: (\d+))?$", trace, re.M)
            self.assertEqual(len(commands), 23)
            self.assertEqual([(k, int(a)) for k, _, a, _ in commands[:15]],
                             [("W", 1024), ("W", 1984), ("W", 1032), ("W", 1992),
                              ("W", 1088), ("W", 1968), ("W", 1104), ("W", 1952),
                              ("W", 1128), ("W", 1936), ("W", 1040), ("W", 2000),
                              ("E", 0), ("W", 1048), ("W", 2008)])
            # D03 V1 permits only common records with an EN+START/END pair; a torn
            # header or unprovable strict chain rejects instead of publishing stale data.
            # Bits 0/1/2 represent latest A, X and all-FF, not historical A or defaults.
            masks = [(7, 0, 0), (0, 0, 0), (0, 0, 0), (0, 0, 0),
                     (0, 0, 0), (0, 0, 1), (1, 0, 0), (0, 0, 3),
                     (3, 3, 3), (3, 0, 7), (7, 0, 0), (0, 0, 7),
                     (7, 4, 7)] + [(7, 7, 7)] * 10
            total = 0
            for (_, raw, _, _), expected_masks in zip(commands, masks):
                number = int(raw)
                for phase, mask in zip(("before", "partial", "after"), expected_masks):
                    with self.subTest(command=number, phase=phase):
                        run("run", source, phase, number, snap, expected=23)
                        image = snap.read_bytes()
                        if number < 13 or (number == 13 and phase == "before"):
                            self.assertEqual(image[:PAGE], old[:PAGE], "premature source mutation")
                        if number == 13 and phase == "before":
                            alone = tmp / "target-only.bin"
                            alone.write_bytes(ERASED + image[PAGE:])
                            self.assertEqual(cold(alone), 7, "target not independently recoverable")
                        if number == 13 and phase == "after" or number > 13:
                            self.assertEqual(image[:PAGE], ERASED)
                        self.assertEqual(cold(snap), mask)
                        total += 1
            run("run", source, "partial-tail", 13, snap, expected=23)
            self.assertEqual(cold(snap), 0)
            for fault in ("missing", "extra", "wrong-key", "bad-address", "bad-data", "verify-io", "end-read"):
                with self.subTest(fault=fault):
                    output = run("run", source, fault, 999, snap)
                    self.assertIn("source_erase=0 mixed=0", output)
                    self.assertIn("caught=1", output)
                    self.assertIn("result=1", output)
                    self.assertIn("k0=0:41 k1=0:58 k2=0:ff", output)
                    self.assertEqual(snap.read_bytes()[:PAGE], old[:PAGE])
                    cold(snap)
            # Reject every pre-erase command failure, not only backup END. Both copies
            # must succeed before the strict decoder or any source erase runs.
            for number in range(1, 13):
                with self.subTest(failed_write=number):
                    output = run("run", source, "fail", number, snap)
                    self.assertIn("source_erase=0 mixed=0", output)
                    self.assertIn("caught=1", output)
                    self.assertIn("result=1", output)
                    self.assertIn("k0=0:41 k1=0:58 k2=0:ff", output)
                    self.assertEqual(snap.read_bytes()[:PAGE], old[:PAGE])
                    cold(snap)
            for number in range(13, 24):
                with self.subTest(failed_after_proof=number):
                    output = run("run", source, "fail", number, snap)
                    self.assertIn("caught=1", output)
                    self.assertIn("result=1", output)
                    self.assertEqual(cold(snap), 7)
            output = run("run", source, "erase-lied", 999, snap)
            self.assertIn("caught=1", output)
            self.assertIn("result=1", output)
            self.assertEqual(snap.read_bytes()[PAGE + 24:PAGE + 32], b"\xff" * 8)
            cold(snap)
            for fault in ("full", "tight-full", "max-full"):
                with self.subTest(capacity=fault):
                    output = run("run", source, fault, 999, snap)
                    self.assertIn("writes=0 source_erase=0 mixed=0 events=0", output)
                    self.assertIn("result=6", output)
                    self.assertEqual(snap.read_bytes(), old)
            self.assertIn("source_erase=1 mixed=0", run("run", source, "tight-fit", 999, snap))
            # The public FEE descriptor has a 16-bit logical length, but the Flash
            # method takes 32 bits. This legal 2 x 70 KiB geometry is not the EVB.
            big_exe = tmp / "large.exe"
            big_image = tmp / "max.bin"
            build(big_exe, "-DGC_TEST_LARGE")
            for action in ("large-write", "large-cold", "large-cold"):
                subprocess.run([big_exe, action, big_image], cwd=tmp, check=True, timeout=8)
            print(f"GC: {len(commands)} media commands, {total + 1} cut images x 2 cold mounts; "
                  "target alone, 23 explicit errors, 8 media faults, 4 capacities.")


if __name__ == "__main__":
    unittest.main()
