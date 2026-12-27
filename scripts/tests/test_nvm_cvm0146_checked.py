"""Join FEE, the CVM0146 binding, D05 driver and vendor SDK against the D05 FTFC model."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_flash_cvm0146 import HERE, SRC, HISTORICAL_ROOT, sources, build as build_d05


def build_joint(tmp, src=SRC, historical=False):
    sdk = src / "cpu/cvm0146/sdk"
    # This also installs the exact register-effect shims used in the D05 regression.
    baseline = build_d05(tmp, checked=True, src=src, historical=historical)
    subprocess.run([baseline, "board-fstat"], check=True, timeout=5)
    nvm = src / "mid/nvm"
    exe = tmp / "nvm-dflash.exe"
    queue = "ufm_nvm_queue.c"
    if historical:
        queue = "nvm_queue.c"
    nvm_sources = ["nvm.c", "nvm_block.c", queue, "nvm_statemachine.c",
               "fee/fee.c", "fee/fee_initialization.c"]
    subprocess.run([
        "gcc", "-DMCU_CVM0146FMLQ", "-DTEST_CHECKED", "-DFLASHDRV_CHECKED_POLL_LIMIT=8",
        "-std=gnu11", "-O1", "-Werror=implicit-function-declaration",
        "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast",
        "-I", tmp, "-I", src / "include", "-I", sdk / "drivers/flash",
        "-I", sdk, "-I", sdk / "reg", "-I", nvm, "-I", src / "drivers/flash",
        "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
        *(["-DTEST_HISTORICAL_DRIVER"] if historical else []), HERE / "nvm_cvm0146_checked.c",
        *sources(src, historical), *(nvm / s for s in nvm_sources), "-o", exe,
    ], check=True)
    return exe


class TestNvmCheckedDFlash(unittest.TestCase):
    def exercise(self, tmp, src=SRC, historical=False):
        exe = build_joint(tmp, src, historical)
        traces = []
        images = []

        def run(case, *args):
            result = subprocess.run([exe, case, *args], check=True, timeout=5, capture_output=True)
            print(result.stdout.decode("ascii").splitlines()[-1])
            traces.append(result.stdout)

        for case in ("raw-ff", "probe", "write-erase", "bounds", "program-error", "erase-error",
                     "eee", "prior-ecc", "late", "unknown-sector"):
            with self.subTest(case=case):
                run(case)
        image = tmp / "mapped-ff.bin"
        run("save-ff", image)
        self.assertEqual(image.stat().st_size, 2048)
        images.append(image.read_bytes())
        run("load-ff", image)
        image = tmp / "nvm-crc8.bin"
        for case in ("save-value", "load-value", "damage-crc", "load-bad"):
            run(case, image)
            images.append(image.read_bytes())
        return traces, images

    def test_boundaries_and_cold_boot(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            candidate = self.exercise(tmp)
            if HISTORICAL_ROOT:
                baseline = tmp / "historical"
                baseline.mkdir()
                reference = self.exercise(baseline, Path(HISTORICAL_ROOT) / "src", historical=True)
                self.assertEqual(candidate, reference)


if __name__ == "__main__":
    unittest.main()
