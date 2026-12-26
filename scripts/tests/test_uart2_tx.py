"""Build the UART2 source in both TX modes without touching the target project."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class Uart2Tx(unittest.TestCase):
    def test_transmit(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            (tmp / "ulp").mkdir()
            (tmp / "ulp/sys.h").write_text("""
#pragma once
#include <time.h>
time_t time_get(int ms);
int time_left(time_t deadline);
""")
            exe = tmp / "uart.exe"
            for slots in (0, 2, 5):
                with self.subTest(slots=slots):
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Werror", "-I", tmp, "-I", "src/include",
                        "-DCONFIG_UART2_RXFIFO_SZ=8", f"-DCONFIG_UART2_TXFIFO_SZ={slots}",
                        "scripts/tests/uart2_tx.c", "-o", exe,
                    ], cwd=ROOT, check=True)
                    subprocess.run([exe], cwd=tmp, check=True, timeout=5)
