from pathlib import Path
import subprocess
import tempfile
import unittest


class UdsElapsed(unittest.TestCase):
    def test_elapsed_matches_ticks(self):
        here = Path(__file__).resolve().parent
        mid = here.parents[2] / "src/mid"
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "elapsed.exe"
            subprocess.run([
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                "-I", mid / "isotp", "-I", mid / "uds/user",
                here / "uds_elapsed.c", mid / "isotp/isotp.c",
                mid / "uds/stack/uds.c", mid / "uds/user/uds_service10.c",
                "-o", exe,
            ], check=True)
            subprocess.run([exe], timeout=5, check=True)
