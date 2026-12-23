"""Join FEE, the CVM0146 binding, D05 driver and vendor SDK against the D05 FTFC model."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_flash_cvm0146 import HERE, SDK, SRC, build as build_d05


def build_joint(tmp):
    # This also installs the exact register-effect shims used in the D05 regression.
    baseline = build_d05(tmp, checked=True)
    subprocess.run([baseline, "board-fstat"], check=True, timeout=5)
    nvm = SRC / "mid/nvm"
    exe = tmp / "nvm-dflash.exe"
    sources = ["nvm.c", "nvm_block.c", "nvm_queue.c", "nvm_statemachine.c",
               "fee/fee.c", "fee/fee_initialization.c"]
    subprocess.run([
        "gcc", "-DMCU_CVM0146FMLQ", "-DTEST_CHECKED", "-DFLASHDRV_CHECKED_POLL_LIMIT=8",
        "-std=gnu11", "-O1", "-Werror=implicit-function-declaration",
        "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast",
        "-I", tmp, "-I", SRC / "include", "-I", SDK / "drivers/flash",
        "-I", SDK, "-I", SDK / "reg", "-I", nvm, HERE / "nvm_cvm0146_checked.c",
        SDK / "drivers/flash/flash_drv.c", SRC / "drivers/flash/flash_cvm0146.c",
        *(nvm / s for s in sources), "-o", exe,
    ], check=True)
    return exe


class TestNvmCheckedDFlash(unittest.TestCase):
    def test_boundaries_and_cold_boot(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            exe = build_joint(tmp)
            for case in ("raw-ff", "probe", "write-erase", "bounds", "program-error", "erase-error",
                         "eee", "prior-ecc", "late", "unknown-sector"):
                with self.subTest(case=case):
                    subprocess.run([exe, case], check=True, timeout=5)
            image = tmp / "mapped-ff.bin"
            subprocess.run([exe, "save-ff", image], check=True, timeout=5)
            self.assertEqual(image.stat().st_size, 2048)
            subprocess.run([exe, "load-ff", image], check=True, timeout=5)
            for case in ("save-value", "load-value", "damage-crc", "load-bad"):
                subprocess.run([exe, case, tmp / "nvm-crc8.bin"], check=True, timeout=5)


if __name__ == "__main__":
    unittest.main()
