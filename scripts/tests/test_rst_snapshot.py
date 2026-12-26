"""Strict C99 actual startup/driver fixture, with only SDK and platform services simulated."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ResetSnapshotTest(unittest.TestCase):
    def test_startup_snapshot(self):
        gcc = shutil.which("gcc")
        self.assertIsNotNone(gcc, "GCC is required")
        compilers = [gcc]
        clang = shutil.which("clang")
        if clang:
            compilers.append(clang)
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            for name in ("ulp", "shell"):
                (tmp / name).mkdir()
            (tmp / "ulp/sys.h").write_text(
                '#pragma once\n#include <stddef.h>\n#include <stdint.h>\n#include <stdbool.h>\n'
                '#include "reset_drv.h"\n'
                '#include "ftfc_reg.h"\n#include "drivers/flash/flash_drv.h"\n'
                'typedef struct {ResetDrvType resetDrv; FlashDrvType flashDrv;} McuType;\n'
                'extern McuType cvm_mcu;\n'
                'void Mcu_Init(McuType *);\n'
                'void sys_init(void), sys_timer_init(void), __sys_init(void), time_init(void);\n'
                'int gpio_init(void); void led_init(void), console_Init(void), shell_Init(void);\n'
                'void __sys_ready(void), time_isr(void), __sys_tick(void), NVIC_SystemReset(void);\n'
                'void host_stop(void);\n'
                '#define __weak __attribute__((weak))\n#define __NOP() host_stop()\n'
                '#define __WFI() ((void)0)\n',
                encoding="ascii")
            for header in ("ulp/led.h", "ulp/gpio.h", "ulp/sys_timer.h", "shell/shell.h"):
                (tmp / header).touch()
            masks = [(0, 0), (0x2000, 0x2800), (0x0808, 0x2000),
                     (0x3FFF, 0x3FFF), (0x1555, 0x2AAA)]
            masks += [(1 << i, 0) for i in range(14)]
            masks += [(0, 1 << i) for i in range(14)]
            for cc in compilers:
                for short in (False, True):
                    for enabled in (0, 1):
                        with self.subTest(compiler=cc, short_enum=short, enabled=enabled):
                            exe = tmp / "rst.exe"
                            options = ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic"]
                            if short:
                                options.append("-fshort-enums")
                            sources = [ROOT / "scripts/tests/rst_snapshot.c",
                                       ROOT / "src/lib/sys/sys_cvm0146.c"]
                            cases = [("wdg-stop", 0x0808, 0x2000)]
                            if enabled:
                                sources.append(ROOT / "src/drivers/rst/rst_cvm0146.c")
                                cases += [("primary", 0, 0)]
                                cases += [("capture", r, s) for r, s in masks]
                            else:
                                cases.append(("capture", 0x2000, 0x2800))
                            subprocess.run([cc, *options, f"-DCONFIG_DRIVER_RST={enabled}",
                                            "-DCONFIG_SYS_TIMER=1", "-DCONFIG_DRIVER_GPIO=1",
                                            "-DCONFIG_DRIVER_CONSOLE=1", "-DCONFIG_LIB_SHELL=1",
                                            "-I", tmp, "-I", ROOT / "src/include",
                                            "-I", ROOT / "src/cpu/cvm0146/sdk/drivers/reset",
                                            "-I", ROOT / "src/cpu/cvm0146/sdk",
                                            "-I", ROOT / "src/cpu/cvm0146/sdk/reg",
                                            *sources, "-o", exe], cwd=tmp, check=True)
                            for case, recent, sticky in cases:
                                with self.subTest(case=case, recent=recent, sticky=sticky):
                                    subprocess.run([exe, case, str(recent), str(sticky)],
                                                   cwd=tmp, timeout=5, check=True)


if __name__ == "__main__":
    unittest.main()
