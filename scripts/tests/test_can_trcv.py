"""Compile the real transceiver base and subclasses against a fake GPIO layer."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
GPIO_H = """#ifndef ULP_GPIO_H
#define ULP_GPIO_H
#define GPIO_NONE 0
typedef struct gpio_s gpio_t;
int gpio_cfg_h(int gpio);
int gpio_set_h(int gpio, int high);
int gpio_read_checked(gpio_t *gpio);
#endif
"""
SYS_TIME_H = """#ifndef ULP_SYS_TIME_H
#define ULP_SYS_TIME_H
#include <stdint.h>
void udelay(int16_t us);
#endif
"""


class CanTrcvStates(unittest.TestCase):
    def test_host_state_machine(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            (tmp / "ulp").mkdir()
            (tmp / "ulp/gpio.h").write_text(GPIO_H, encoding="ascii")
            (tmp / "ulp/sys_time.h").write_text(SYS_TIME_H, encoding="ascii")
            exe = tmp / "can_trcv_states.exe"
            subprocess.run([
                "gcc", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
                "-I", str(tmp), "-I", "src/include",
                "scripts/tests/can_trcv_states.c",
                "src/drivers/can_trcv/can_trcv_tja1042.c",
                "src/drivers/can_trcv/can_trcv_tja1043.c",
                "-o", str(exe),
            ], cwd=ROOT, check=True)
            subprocess.run([exe], cwd=tmp, check=True, timeout=5)


if __name__ == "__main__":
    unittest.main()
