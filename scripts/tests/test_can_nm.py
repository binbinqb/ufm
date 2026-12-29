"""Compile the foreground NM implementation in both enum layouts."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class CanNmStates(unittest.TestCase):
    def test_timing(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "can_nm_states.exe"
            for layout in ("-fno-short-enums", "-fshort-enums"):
                with self.subTest(layout=layout):
                    subprocess.run([
                        "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", layout,
                        "-Isrc/include", "scripts/tests/can_nm_states.c",
                        "src/mid/can_nm/can_nm.c", "-o", str(exe),
                    ], cwd=ROOT, check=True)
                    subprocess.run([exe], cwd=folder, check=True, timeout=5)
