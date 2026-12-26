"""Compile the real CVM0146 sys_init and service path; only MMIO and the board are simulated."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[1] / "src"
SDK = SRC / "cpu/cvm0146/sdk"
CASES = ("wrap", "cold", "cold-masked", "delayed", "disabled-reconfigure", "inherit",
         "inherit-int", "inherit-debug", "inherit-stop", "inherit-window",
         "inherit-lpo", "inherit-div", "inherit-update", "inherit-rcs", "inherit-timeout",
         "pre-sync-stuck", "locked-disabled", "prior-open", "byte-test",
         "post-first-stuck", "post-sync-stuck", "post-sync-masked", "post-unlocked",
         "write-ignored", "post-test", "rm-reset-image",
         "sdk-window", "sdk-test", "sdk-disable", "sdk-zero-budget", "sdk-bad-timeout",
         "sdk-test-clear", "sdk-test-reset", "legacy-window", "legacy-normal", "legacy-enabled")
SYS_H = """
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <time.h>
#include "wdg_drv.h"
#include "ftfc_reg.h"
#include "drivers/flash/flash_drv.h"
typedef struct { WdgDrvType wdgDrv; int resetDrv; FlashDrvType flashDrv; } McuType;
extern McuType cvm_mcu;
#define __weak __attribute__((weak))
#define __NOP() host_stop()
#define __WFI() ((void)0)
#define NVIC_SystemReset() ((void)0)
#define RESETDRV_SOURCE_WDG 1
int ResetDrv_IsResetCaused(int *, int);
void host_stop(void), Mcu_Init(McuType *);
void __sys_init(void), time_init(void), led_init(void), console_Init(void), shell_Init(void);
void __sys_ready(void), time_isr(void), __sys_tick(void), sys_init(void), sys_feed(void);
uint32_t __get_PRIMASK(void);
void __disable_irq(void), __set_PRIMASK(uint32_t);
time_t time_get(int);
int32_t time_left(time_t);
"""

def build_test(folder, *, interval=4000, shell=0, source=None, driver=None, reject_interval=False):
    folder.mkdir(parents=True, exist_ok=True)
    headers = {"drivers/cpu/cmsis/cmsis_compiler.h": '#include "ulp/sys.h"\n#define __STATIC_FORCEINLINE static inline __attribute__((always_inline))\n',
               "ulp/sys.h": SYS_H, "ulp/led.h": "", "ulp/gpio.h": "",
               "ulp/sys_timer.h": "", "shell/shell.h": "",
               "shell/cmd.h": "#pragma once\nstruct cmd { const char *name; int (*fn)(int,char**); const char *help; };\n#define DECLARE_CMD(x) struct cmd x\n"}
    for rel, contents in headers.items():
        dest = folder / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(contents, encoding="utf-8")
    # Read-through register model: test and SDK share the real register layout.
    (folder / "wdg_reg.h").write_text(
        '#pragma once\n#define WdgReg_GetCsVal native_cs\n'
        '#define WdgReg_IsSuccessConfig native_success\n#define WdgReg_IsDoneConfigSync native_done\n#include "' +
        (SDK / "reg/wdg_reg.h").as_posix() +
        '"\n#undef WdgReg_GetCsVal\nuint32_t host_cs(const WdgRegType *reg);\n'
        '#define WdgReg_GetCsVal host_cs\n#undef WdgReg_IsSuccessConfig\n#undef WdgReg_IsDoneConfigSync\n'
        'uint8_t legacy_success(WdgRegType *);\nuint8_t legacy_done(WdgRegType *);\n'
        '#define WdgReg_IsSuccessConfig legacy_success\n#define WdgReg_IsDoneConfigSync legacy_done\n', encoding="utf-8")
    (folder / "ext_board.c").write_text(
        "extern unsigned ext_init, ext_feed;\n"
        "void cvm_external_wdg_init(void) { ++ext_init; }\n"
        "void cvm_external_wdg_service(void) { ++ext_feed; }\n", encoding="utf-8")
    unit = source or SRC / "drivers/wdg/wdg_cvm0146.c"
    exe = folder / "wdg.exe"
    args = ["gcc", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
            f"-DCONFIG_IWDG_INTERVAL={interval}", f"-DCONFIG_LIB_SHELL={shell}",
            f"-DCONFIG_DRIVER_CONSOLE={shell}", f"-DCONFIG_WDG_CMD={shell}",
            '-DWDG_IMPLEMENTATION="' + unit.as_posix() + '"',
            "-I", folder, "-I", SRC / "include", "-I", SRC / "cpu/cvm0146", "-I", SDK / "drivers/wdg", "-I", SDK / "reg", "-I", SDK,
            HERE / "wdg_startup.c", driver or SDK / "drivers/wdg/wdg_drv.c",
            SRC / "lib/sys/sys_cvm0146.c", folder / "ext_board.c", "-o", exe]
    if reject_interval:
        result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if result.returncode == 0 or b"CVM0146 watchdog interval must be 0 or 10..131070 ms" not in result.stdout:
            raise AssertionError("Invalid interval did not fail the configuration guard")
        return None
    subprocess.run(args, check=True)
    return exe


@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TestCvmWatchdog(unittest.TestCase):
    def test_interval_contract(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for ms in (-1, 1, 9, 131071):
                with self.subTest(outside_ms=ms):
                    build_test(root / str(ms), interval=ms, reject_interval=True)
            for ms in (10, 131070):
                with self.subTest(boundary_ms=ms):
                    build_test(root / str(ms), interval=ms)

    def test_required_watchdog(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = build_test(Path(tmp))
            for case in CASES:
                with self.subTest(case=case):
                    subprocess.run([exe, case], check=True, timeout=5)

    def test_product_hooks_and_shell(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            subprocess.run([build_test(root / "off", interval=0), "disabled"], check=True, timeout=5)
            subprocess.run([build_test(root / "debug", shell=1), "cold"], check=True, timeout=5)
            off_debug = build_test(root / "off-debug", interval=0, shell=1)
            output = subprocess.check_output([off_debug, "disabled"], timeout=5, text=True)
            self.assertIn("internal=not-managed", output)
