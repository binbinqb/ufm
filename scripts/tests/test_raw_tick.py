"""Run the CVM0146 clock, CanIf receive path and TurnLamp foreground on the host."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SRC = ROOT / "src"
LAMP = ROOT / "project/turn_lamp"

# Only clock registers and board I/O are simulated. All test paths link time_cm4.c.
SYS_H = """
#pragma once
#include <stdbool.h>
#include <stddef.h>
#define CONFIG_CPU_CVM0146 1
#define CONFIG_CORE_MHZ 120
#define CONFIG_CANIF_RX_QUEUE_SIZE 2
#define CONFIG_CANIF_TX_QUEUE_SIZE 2
#include "ulp/sys_time.h"
struct tick_regs { volatile uint32_t LOAD, VAL, CTRL; };
struct host_mcu { int clockDrv; };
extern struct tick_regs host_tick;
extern struct host_mcu cvm_mcu;
#define SysTick (&host_tick)
struct host_scb_regs { volatile uint32_t ICSR; };
static inline struct host_scb_regs *test_scb(void) {
    static struct host_scb_regs regs;
    return &regs;
}
#define SCB test_scb()
#define SCB_ICSR_PENDSTCLR_Msk (1UL << 25U)
#define SysTick_CTRL_CLKSOURCE_Msk 4U
#define SysTick_CTRL_TICKINT_Msk 2U
#define SysTick_CTRL_ENABLE_Msk 1U
#define __get_PRIMASK() 0U
#define __get_BASEPRI() 0U
#define __get_FAULTMASK() 0U
#define __disable_irq() ((void)0)
#define __NOP() ((void)0)
#define CLOCKDRV_CORE 0
static inline bool ClockDrv_GetFreq(int *drv, int source, uint32_t *hz)
{
    (void)drv; (void)source;
    *hz = 120000000;
    return true;
}
static inline unsigned SysTick_Config(uint32_t n) { host_tick.LOAD = n - 1; host_tick.CTRL = 7U; return 0; }
void sys_init(void);
void sys_update(void);
void sys_feed(void);
"""

@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TestRawTick(unittest.TestCase):
    def build_and_run(self, sources, includes, cases):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "ulp").mkdir()
            (root / "ulp/sys.h").write_text(SYS_H)
            (root / "intrinsics.h").touch()
            (root / "ulp/gpio.h").write_text("typedef int gpio_t;\n#define gpio_read_fast(pin) 0\n")
            exe = root / "test.exe"
            flags = ["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-I", root, "-I", SRC / "include"]
            for inc in includes:
                flags.extend(["-I", inc])
            subprocess.run([*flags, SRC / "drivers/time_cm4.c", *sources, "-o", exe], check=True)
            for case in cases:
                with self.subTest(case=case):
                    subprocess.run([exe, case], check=True, timeout=5)

    def test_queue_age_at_zero(self):
        canif, dbc = SRC / "mid/canif", SRC / "mid/dbc"
        self.build_and_run([HERE / "raw_tick.c", canif / "canif.c", canif / "can_buf_rx.c", canif / "can_buf_tx.c", dbc / "dbc_rx.c"],
                           [canif, dbc], ["199", "200", "201"])

    def test_turn_lamp_foreground(self):
        self.build_and_run([HERE / "turn_lamp_tick.c"], [LAMP, LAMP / "generated/rte",
                           SRC / "boards/cvm0146_evb"], ["startup", "wrap"])
