"""Verify the shared UDS server in default and constrained target builds."""
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
MID = HERE.parents[2] / "src/mid"


class SharedUds(unittest.TestCase):
    def test_default_and_small_capacity(self):
        for rx_size, tx_size in ((4096, 512), (258, 8)):
            with self.subTest(rx=rx_size, tx=tx_size), tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp) / "uds-shared.exe"
                subprocess.run([
                    "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-DUFM_TEST_NEW_API",
                    f"-DUDS_MAX_PAYLOAD_SIZE={rx_size}", f"-DUDS_RSP_LEN_MAX={tx_size}",
                    "-I", MID / "isotp", "-I", MID / "uds/user",
                    HERE / "uds_shared.c", MID / "isotp/isotp.c",
                    MID / "uds/stack/uds.c", MID / "uds/user/uds_service22.c",
                    "-o", exe,
                ], check=True, timeout=60)
                subprocess.run([exe], timeout=5, check=True)


if __name__ == "__main__":
    unittest.main()