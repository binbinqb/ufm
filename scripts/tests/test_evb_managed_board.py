"""Run actual EVB managed roles, TJA1042 and startup snapshot with simulated source flags."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ManagedBoardTest(unittest.TestCase):
    def test_cold_and_containment(self):
        if shutil.which("gcc") is None:
            self.fail("GCC is required for the managed board contract")
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            (tmp / "ulp").mkdir()
            (tmp / "ulp/sys.h").write_text(
                "#pragma once\n#include <stdint.h>\n#include <stdbool.h>\n"
                "#include <stddef.h>\n#include <stdio.h>\n#include \"reset_drv.h\"\n"
                "typedef struct {ResetDrvType resetDrv;} McuType;\n"
                "extern McuType cvm_mcu;\n", encoding="ascii")
            # 生成的 can_cfg.h 会包含 ulp/config.h。只使用下方显式传入的测试开关。
            (tmp / "ulp/config.h").write_text("#pragma once\n", encoding="ascii")
            (tmp / "ulp/adc.h").touch()
            (tmp / "ulp/gpio.h").write_text(
                "#pragma once\n"
                "typedef const struct {int handle;} gpio_t;\n"
                "enum {ID_CAN0_STB, ID_CAN0_RX, ID_CAN0_TX, ID_CAN1_STB, ID_CAN1_RX, ID_CAN1_TX};\n"
                "#define GPIO_NONE (-1)\n#define GPIO_DECLARE_INV(...)\n"
                "#define GPIO_DECLARE_AF3(...)\n#define GPIO_DECLARE_AF5(...)\n"
                "#define GPIO_DECLARE(mode, binding, name) gpio_t gpio_##name = {ID_##name};\n"
                "#define GPIO_HANDLE(name) ID_##name\n"
                "int gpio_cfg_h(int gpio);\nint gpio_set_h(int gpio, int high);\n"
                "int gpio_read_checked(gpio_t *pin);\n", encoding="ascii")
            # Source numbering is the SDK public enum in reset_drv.h, verified by the fixture.
            por = 1 << 13
            triple = por | (1 << 12) | (1 << 3)
            masks = sorted({0, por, triple, (1 << 14) - 1} |
                           {1 << n for n in range(14)} |
                           {por | (1 << n) for n in range(14)} |
                           {triple | (1 << n) for n in range(14)})
            start_faults = ("cfg", "high", "pad-low", "pad-error", "rx", "tx", "init", "filter", "status", "passive")
            contain_cases = ("cached-low", "cached-error", "cached-high", "normal", "contain-fail",
                             "enable-write-fail", "enable-pad-fail", "enable-status-fail", "enable-passive")
            # Compile the unmodified production board source in this test-only
            # translation unit to exercise its private admission predicate.
            board_policy = tmp / "board_with_policy.c"
            board_policy.write_text(
                '#include "board_cfg.c"\n'
                'bool fixture_cold_reset(uint16_t mask) { return cold_reset(mask); }\n',
                encoding="ascii")
            for short in (False, True):
                for probe in (0, 1):
                    with self.subTest(short_enum=short, probe=probe):
                        exe = tmp / f"board-{short}-{probe}.exe"
                        compiler = ["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic"]
                        if short:
                            compiler.append("-fshort-enums")
                        subprocess.run([
                            *compiler, "-DCONFIG_TASK_EVB_BODY_DEMO=1", "-DCONFIG_CAN_MANAGED=1", "-DCONFIG_CPU_CVM0146=1",
                            "-DCONFIG_DRIVER_GPIO=1", "-DCONFIG_DRIVER_CAN0=1", "-DCONFIG_DRIVER_CAN1=1",
                            f"-DCONFIG_EVB_BODY_DEMO_COLD_PROBE={probe}",
                            f"-DCONFIG_DRIVER_RST={probe}", "-I", tmp,
                            "-I", ROOT / "src/include", "-I", ROOT / "src/boards/cvm0146_evb",
                            "-I", ROOT / "src/cpu/cvm0146/sdk/drivers/reset",
                            "-I", ROOT / "project/evb_body_demo/generated",
                            ROOT / "project/evb_body_demo/generated/can_cfg.c",
                            ROOT / "scripts/tests/evb_managed_board.c",
                            board_policy if probe else ROOT / "src/boards/cvm0146_evb/board_cfg.c",
                            ROOT / "src/drivers/can_trcv/can_trcv_tja1042.c",
                            *([ROOT / "src/drivers/rst/rst_cvm0146.c"] if probe else []), "-o", exe,
                        ], cwd=tmp, check=True)
                        for mask in masks:
                            with self.subTest(mask=mask):
                                subprocess.run([exe, "mask", str(mask)], cwd=tmp, check=True, timeout=5)
                        if probe:
                            subprocess.run([exe, "policy", "all"], cwd=tmp, check=True, timeout=5)
                            for scenario in ("unavailable", "reject", "shared"):
                                with self.subTest(snapshot=scenario):
                                    result = subprocess.run([exe, "snapshot", scenario], cwd=tmp,
                                                            check=True, timeout=5, capture_output=True,
                                                            text=True)
                                    log = result.stdout
                                    if scenario == "unavailable":
                                        self.assertEqual(log.count("reset_snapshot=unavailable"), 2)
                                        self.assertEqual(log.count("reset_sources="), 2)
                                    elif scenario == "reject":
                                        self.assertEqual(log.count("reset_sources=00000808"), 2)
                                        self.assertEqual(log.count("reset_sticky=00002800"), 2)
                                    else:
                                        self.assertEqual(log.count("reset_sources=00002000"), 2)
                                        self.assertEqual(log.count("reset_sticky=00002800 reset_primary=13"), 2)
                            subprocess.run([exe, "legacy", "owned"], cwd=tmp, check=True, timeout=5)
                            for action, cases in (("start", start_faults), ("contain", contain_cases)):
                                for case in cases:
                                    with self.subTest(action=action, case=case):
                                        subprocess.run([exe, action, case], cwd=tmp, check=True, timeout=5)
