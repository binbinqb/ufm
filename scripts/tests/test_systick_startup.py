"""Run time_init via the CVM0146 sys_init and use the checkout's CMSIS SysTick_Config."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SRC = ROOT / "src"
CLOCK_CASES = ("normal", "gpio-error", "query-error", "zero", "low", "wrong-profile", "fractional",
               "high", "primask", "basepri", "faultmask", "cmsis-error", "bad-load",
               "no-irq", "no-core", "disabled", "cmsis-range")

SYS_H = """
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define CONFIG_CPU_CVM0146 1
#define CONFIG_CORE_MHZ 120
#define CONFIG_SYS_TIMER 1
#define CONFIG_DRIVER_GPIO 1
#define CONFIG_DRIVER_CONSOLE 1
#define CONFIG_LIB_SHELL 1
#ifdef HOST_UNSIGNED_TIME
#include <time.h>
#define time_t uint32_t
#endif
#include "ulp/sys_time.h"
#include "ftfc_reg.h"
#include "drivers/flash/flash_drv.h"
typedef struct { int clockDrv; FlashDrvType flashDrv; } McuType;
extern McuType cvm_mcu;
struct tick_regs { volatile uint32_t LOAD, VAL, CTRL; };
struct scb_regs { volatile uint32_t ICSR; };
extern struct tick_regs host_tick;
extern struct scb_regs host_scb;
#define SysTick (&host_tick)
#define SCB (&host_scb)
#define CLOCKDRV_CORE 0
#define SysTick_LOAD_RELOAD_Msk 0xffffffUL
#define SysTick_CTRL_CLKSOURCE_Msk 4U
#define SysTick_CTRL_TICKINT_Msk 2U
#define SysTick_CTRL_ENABLE_Msk 1U
#define SCB_ICSR_PENDSTCLR_Msk (1UL << 25U)
#define __STATIC_INLINE static inline
#define __NVIC_PRIO_BITS 4
#define SysTick_IRQn (-1)
#define __weak
#define __WFI() ((void)0)
#define __NOP() host_stop()
#define NVIC_SystemReset() ((void)0)
bool ClockDrv_GetFreq(int *, int, uint32_t *);
uint32_t __get_PRIMASK(void);
uint32_t __get_BASEPRI(void);
uint32_t __get_FAULTMASK(void);
void __disable_irq(void);
uint32_t SysTick_Config(uint32_t);
void NVIC_SetPriority(int, uint32_t);
void Mcu_Init(McuType *);
void sys_timer_init(void);
void __sys_init(void);
int gpio_init(void);
void led_init(void);
void console_Init(void);
void shell_Init(void);

void __sys_ready(void);
void __sys_tick(void);
void host_stop(void);
void sys_init(void);
void SysTick_Handler(void);
"""

def build_test(folder, source=None, *, baseline=False, unsigned_time=False):
    for name in ("ulp/sys.h", "ulp/led.h", "ulp/gpio.h",
                 "ulp/sys_timer.h", "shell/shell.h", "intrinsics.h"):
        header = folder / name
        header.parent.mkdir(parents=True, exist_ok=True)
        header.write_text(SYS_H if name == "ulp/sys.h" else "")
    cmsis = (SRC / "cpu/cvm0146/sdk/drivers/cpu/cmsis/core_cm4.h").read_text(encoding="utf-8")
    start = cmsis.index("__STATIC_INLINE uint32_t SysTick_Config(")
    end = cmsis.index("\n}", start) + 2
    (folder / "cmsis_systick.inc").write_text(cmsis[start:end].replace("SysTick_Config(", "cmsis_config(", 1))
    exe = folder / "startup.exe"
    unit = source or (SRC / "drivers/time_cm4.c")
    flags = ["gcc", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
             "-I", folder, "-I", SRC / "include", "-I", SRC / "cpu/cvm0146/sdk",
             "-I", SRC / "cpu/cvm0146/sdk/reg", '-DTIME_IMPLEMENTATION="' + unit.as_posix() + '"']
    if unsigned_time:
        flags.append("-DHOST_UNSIGNED_TIME")
    if baseline:
        flags.append("-DOLD_TIMEBASE")
    subprocess.run([*flags, HERE / "systick_startup.c", SRC / "lib/sys/sys_cvm0146.c",
                    "-o", exe], check=True)
    return exe

@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TestSysTickStartup(unittest.TestCase):
    def test_unsigned_deadline_wrap(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = build_test(Path(tmp), unsigned_time=True)
            subprocess.run([exe, "normal"], check=True, timeout=5)

    def test_configured_or_stopped(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = build_test(Path(tmp))
            for case in CLOCK_CASES:
                with self.subTest(case=case):
                    subprocess.run([exe, case], check=True, timeout=5)
