"""Exercise the production RX queue with strict C99 and concurrent host contexts."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[2] / "src"


@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class CanRxAtomicTest(unittest.TestCase):
    def _args(self, root, capacity):
        return [
            "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
            f"-DCONFIG_CANIF_RX_QUEUE_SIZE={capacity}",
            "-I", root, "-I", SRC / "include", "-I", SRC / "mid/canif",
        ]

    def _headers(self, root):
        (root / "ulp").mkdir()
        (root / "ulp/sys.h").write_text(
            "#pragma once\n#include <stddef.h>\n#define CONFIG_CPU_CVM0146 1\n",
            encoding="ascii",
        )

    def test_invalid_capacity_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            self._headers(root)
            for capacity in ("0", "UINT32_MAX"):
                with self.subTest(capacity=capacity):
                    result = subprocess.run([
                        *self._args(root, capacity), "-fsyntax-only",
                        SRC / "mid/canif/can_buf_rx.c",
                    ], capture_output=True, text=True, timeout=15)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("requires an RX capacity", result.stderr)

    def test_two_threads_preserve_frame_and_time(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            self._headers(root)
            for capacity in (1, 4, 32):
                with self.subTest(capacity=capacity):
                    exe = root / f"thread{capacity}.exe"
                    subprocess.run([
                        *self._args(root, capacity), "-O2", "-pthread",
                        SRC / "mid/canif/can_buf_rx.c",
                        HERE / "can_buf_rx_thread.c", "-o", exe,
                    ], check=True)
                    subprocess.run([exe], check=True, timeout=60)
