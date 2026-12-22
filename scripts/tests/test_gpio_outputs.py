"""Compile production GPIO/PCA and TurnLamp C with only the lower hardware boundary faked."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GpioOutputs(unittest.TestCase):
    def test_host_contracts(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)

            def header(name, body=""):
                path = tmp / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(body, encoding="ascii")

            for name in ("ulp/config.h", "ulp/console.h", "shell/ansi.h",
                         "intrinsics.h", "shell/cmd.h", "common/bitops.h"):
                header(name)
            header("ulp_cpu.h", "#pragma once\n#include <stdint.h>\n#include <stdbool.h>\n"
                                "#define __get_BASEPRI() 0\n#define __set_BASEPRI(x) ((void)(x))\n")
            def check(name, sources, flags=()):
                exe = tmp / (name + ".exe")
                command = ["gcc", "-std=gnu99", "-Wall", "-Wextra", "-Werror",
                           "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast",
                           "-DCONFIG_CPU_CVM0146=1", "-I", str(tmp), "-I", "src/include",
                           "-I", ".", "-I", "src/boards/cvm0146_evb", *flags,
                           *sources, "-o", str(exe)]
                subprocess.run(command, cwd=ROOT, check=True, timeout=30)
                subprocess.run([exe], cwd=tmp, check=True, timeout=5)

            check("gpio", ["scripts/tests/gpio_checked.c"])
            for debug in (0, 1):
                for irq in (0, 1):
                    with self.subTest(debug=debug, irq=irq):
                        check("pca", ["scripts/tests/pca_outputs.c", "src/drivers/i2c/pca955x.c",
                                      "src/drivers/gpio/gpio_pca955x.c"],
                              [f"-DCONFIG_DEBUG={debug}", f"-DCONFIG_GPIO_PCA955X_IRQ={irq}"])
            header("ulp/gpio.h", "typedef int gpio_t;\nint host_gpio_set(int pin, int on);\n"
                                 "#define gpio_set_fast(pin, on) host_gpio_set((pin), (on))\n")
            check("turn_lamp", ["scripts/tests/turn_lamp_outputs.c", "project/turn_lamp/hsd_sim.c",
                                "project/turn_lamp/button.c", "project/turn_lamp/turn_lamp.c"])
