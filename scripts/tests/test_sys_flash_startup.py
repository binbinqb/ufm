"""Compile actual sys_init; compare the fault gate with the historical implementation."""
from pathlib import Path
import itertools
import os
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SRC = ROOT / "src"
SDK = SRC / "cpu/cvm0146/sdk"

SYS_H = """
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ftfc_reg.h"
#include "drivers/flash/flash_drv.h"
typedef struct { FlashDrvType flashDrv; } McuType;
extern McuType cvm_mcu;
#define __weak __attribute__((weak))
#define __NOP() host_stop()
#define __WFI() ((void)0)
void host_stop(void), Mcu_Init(McuType *);
void NVIC_SystemReset(void);
void sys_timer_init(void), __sys_init(void), time_init(void);
int gpio_init(void);
void led_init(void), console_Init(void), shell_Init(void), __sys_ready(void);
void time_isr(void), __sys_tick(void), rst_capture_startup(void);
"""

# Independent raw status values, not computed using production test conditions.
CASES = (
    ("done-eee-off", 0x00001280, True),
    ("done-eee-on", 0x00101280, True),
    ("done-error-eee-off", 0x00001680, False),
    ("done-error-eee-on", 0x00101680, False),
    ("not-done-eee-off", 0x00001080, False),
    ("not-done-eee-on", 0x00101080, False),
    ("not-done-error", 0x00001480, False),
    ("not-done-error-eee-on", 0x00101480, False),
    ("done-ecc-and-bus", 0x0F0012C2, True),
)

def build_test(folder, source, nvm, rst, console, historical=False):
    for name in ("ulp/sys.h", "ulp/led.h", "ulp/gpio.h", "ulp/sys_timer.h",
                 "ulp/rst.h", "shell/shell.h"):
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(SYS_H if name == "ulp/sys.h" else "", encoding="ascii")
    exe = folder / "startup.exe"
    flags = ["gcc", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
             f"-DCONFIG_FLASH_NVM={nvm}", f"-DCONFIG_DRIVER_RST={rst}",
             f"-DCONFIG_DRIVER_CONSOLE={console}", f"-DCONFIG_LIB_SHELL={console}",
             "-DCONFIG_SYS_TIMER=1", "-DCONFIG_DRIVER_GPIO=1",
             "-DCONFIG_CONSOLE_UART2=0",
             '-DSYS_IMPLEMENTATION="' + source.as_posix() + '"',
             "-I", folder, "-I", SRC / "include", "-I", SDK, "-I", SDK / "reg"]
    if historical:
        flags.append("-DTEST_HISTORICAL_SYS")
    subprocess.run([*flags, HERE / "sys_flash_startup.c", "-o", exe], check=True)
    return exe


class TestSysFlashStartup(unittest.TestCase):
    def test_startup_health_matrix(self):
        old = os.environ.get("UFM_SYS_FLASH_BASELINE")
        source = SRC / "lib/sys/sys_cvm0146.c"
        if old:
            source = Path(old) / "src/lib/sys/sys_cvm0146.c"
        admitted_faults = 0
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for nvm, rst, console in itertools.product((0, 1), repeat=3):
                exe = build_test(root / f"{nvm}{rst}{console}", source, nvm, rst, console, bool(old))
                for case, status, expected in CASES:
                    result = subprocess.check_output([exe, hex(status)], text=True, timeout=5).strip()
                    with self.subTest(nvm=nvm, reset=rst, console=console, case=case):
                        if old:
                            self.assertTrue(result.startswith("READY"))
                            admitted_faults += not expected
                        else:
                            self.assertTrue(result.startswith("READY" if expected else "STOP"), result)
                        print(f"NVM={nvm} RST={rst} CONSOLE={console} {case}: {result}")
        if old:
            self.assertEqual(admitted_faults, 48)
            print(f"HISTORICAL RED: {admitted_faults} fault cases incorrectly entered normal control")
        else:
            print("CANDIDATE: 72 matrix cases passed")


if __name__ == "__main__":
    unittest.main()
