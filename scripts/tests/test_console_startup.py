"""Exercise the real console registry with a failing UART and optional Shell."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ConsoleStartup(unittest.TestCase):
    def test_uart_registration(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            for name in ("ulp/config.h", "intrinsics.h", "shell/shell.h"):
                path = tmp / name
                path.parent.mkdir(exist_ok=True)
                path.touch()
            (tmp / "ulp/sys.h").write_text("""
#pragma once
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#define sys_assert assert
#define sys_malloc malloc
#define sys_free free
#define time_get(ms) (ms)
static inline int time_left(time_t deadline)
{
    static unsigned polls;
    return ++polls < (unsigned)deadline;
}
""")
            (tmp / "shell/shell.h").write_text("""
void shell_register(console_t *, int, int);
#define shell_free free
#define CONFIG_SHELL_LEN_CMD_MAX 96
#define CONFIG_SHELL_LEN_HIS_MAX 128
""")
            exe = tmp / "console.exe"
            for shell, uart in ((0, 0), (0, 1), (1, 1)):
                with self.subTest(shell=shell, uart=uart):
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Werror", "-I", tmp, "-I", "src/include",
                        "-DCONFIG_CPU_CVM0146=1", f"-DCONFIG_CONSOLE_UART2={uart}",
                        "-DCONFIG_CONSOLE_BAUD=57600", f"-DCONFIG_LIB_SHELL={shell}",
                        "src/drivers/console.c", "scripts/tests/console_startup.c", "-o", exe,
                    ], cwd=ROOT, check=True)
                    subprocess.run([exe], cwd=tmp, check=True, timeout=5)
