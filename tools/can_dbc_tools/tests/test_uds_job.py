"""Optional foreground job lifecycle through production UDS and ISO-TP."""
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
MID = HERE.parents[2] / "src/mid"


class UdsJobTest(unittest.TestCase):
    def test_optional_job(self):
        for rx_size, tx_size in ((4096, 512), (258, 8)):
            with self.subTest(rx=rx_size, tx=tx_size), tempfile.TemporaryDirectory() as tmp:
                executable = Path(tmp) / "uds-job.exe"
                subprocess.run([
                    "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    f"-DUDS_MAX_PAYLOAD_SIZE={rx_size}", f"-DUDS_RSP_LEN_MAX={tx_size}",
                    "-I", MID / "isotp", "-I", MID / "uds/user",
                    HERE / "uds_job.c", MID / "isotp/isotp.c", MID / "uds/stack/uds.c",
                    "-o", executable,
                ], check=True, timeout=60)
                subprocess.run([executable], check=True, timeout=5)


if __name__ == "__main__":
    unittest.main()

