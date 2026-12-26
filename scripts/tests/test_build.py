"""在临时目录验证配置和命令裁剪，不修改开发者的活动工程。"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PRESET = (ROOT / "configs/cvm0146.config").read_text(encoding="utf-8")


class BuildTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.work = Path(temp.name)
        self.config = self.work / ".config"
        self.header = self.work / "autoconfig.h"

    def run_script(self, name, *args, success=True):
        result = subprocess.run(
            [sys.executable, ROOT / "scripts" / name, *args],
            cwd=self.work, capture_output=True, text=True
        )
        self.assertEqual(result.returncode == 0, success, result.stderr)
        return result.stderr

    def configure(self, data):
        self.config.write_text(data, encoding="utf-8")
        self.run_script("tkconfig/cfgc.py", ".config", "autoconfig.h")

    def test_selection_preserves_active_files_on_error(self):
        self.configure(PRESET)
        env = self.work / "make.env"
        env.write_text("old")
        files = [self.config, self.header, env]
        before = [p.read_bytes() for p in files]
        for product in ("a", "b"):
            folder = self.work / "configs" / product
            folder.mkdir(parents=True)
            (folder / "dup.config").write_text(PRESET, encoding="utf-8")
        for name in ("missing.config", "dup.config"):
            self.run_script("prj.py", "cfg", name, success=False)
            self.assertEqual(before, [p.read_bytes() for p in files])
        (folder / "dup.config").rename(folder / "unique.config")
        self.run_script("prj.py", "cfg", "unique.config")
        self.assertFalse(self.header.exists())
        self.assertIn("configs/b/unique.config", env.read_text())

    def test_uart_tx_slots(self):
        key = "CONFIG_UART2_TXFIFO_SZ"
        for slots in ("0", "2", "512", "1", "-1", "08"):
            with self.subTest(slots=slots):
                self.configure(PRESET.replace(key + "=0", key + "=" + slots))
                valid = slots in ("0", "2", "512")
                result = self.run_script("prj.py", "check", ".config", success=valid)
                if not valid:
                    self.assertIn(key, result)
        self.configure(PRESET)
        self.config.write_text(PRESET.replace(key + "=0", key + "=512"))
        self.assertIn(key, self.run_script("prj.py", "check", ".config", success=False))

    def test_stale_header(self):
        self.configure(PRESET)
        self.assertIn('#define CONFIG_BOARD_NAME "CVM0146"', self.header.read_text())
        self.run_script("prj.py", "check", ".config")
        self.config.write_text(PRESET.replace("CONFIG_LIB_SHELL=y", ""))
        error = self.run_script("prj.py", "check", ".config", success=False)
        self.assertIn("CONFIG_LIB_SHELL", error)

    def test_evb_channels(self):
        for missing in ("DRIVER_CAN0", "DRIVER_CAN1", "ISOTP", "CANIF"):
            self.configure(PRESET.replace(f"CONFIG_{missing}=y", ""))
            self.run_script("prj.py", "check", ".config", success=False)
        data = PRESET
        for flag in ("DRIVER_CAN1", "DRIVER_CAN2", "DRIVER_CAN3", "DBC", "EVB_RTE"):
            data = data.replace(f"CONFIG_{flag}=y", "")
        self.configure(data)
        self.run_script("prj.py", "check", ".config")

    def test_evb_product_config_conflicts(self):
        variants = (
            (PRESET.replace("CONFIG_DBC=y", ""), "EVB RTE requires DBC"),
            (PRESET + "\nCONFIG_DBC_BENCH=y\n", "mutually exclusive"),
            (PRESET.replace("CONFIG_TASK_CVM0146_EVB=y", "CONFIG_TASK_TEST=y"),
             "CONFIG_TASK_TEST"),
            (PRESET.replace("CONFIG_DRIVER_GPIO=y", ""), "requires CVM0146 and GPIO"),
            (PRESET + "\nCONFIG_CANIF_RX_QUEUE_SIZE=8\n", "Duplicate EVB configuration"),
        )
        for config, expected in variants:
            with self.subTest(expected=expected):
                self.configure(config)
                self.assertIn(expected, self.run_script("prj.py", "check", ".config", success=False))

    def test_evb_build_switches_require_y_or_n(self):
        for key in ("CONFIG_TASK_CVM0146_EVB", "CONFIG_CANIF", "CONFIG_LIB_SHELL",
                    "CONFIG_DRIVER_CAN3", "CONFIG_CANIF_CMD", "CONFIG_EVB_RTE"):
            with self.subTest(key=key):
                self.configure(PRESET.replace(f"{key}=y", f"{key}=1"))
                error = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn(key, error)
        for bad in ("0", "y "):
            with self.subTest(bad=bad):
                self.configure(PRESET.replace("CONFIG_CANIF=y", f"CONFIG_CANIF={bad}"))
                error = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn("Expected y or n for EVB build switch: CONFIG_CANIF", error)

    def test_evb_driver_and_feature_switches(self):
        # 覆盖普通开关、自动选择的驱动和 choice 中的选项。
        for key in ("DRIVER_ADC0", "DRIVER_ADC1", "DRIVER_UART2", "DRIVER_CRC",
                    "DRIVER_CONSOLE", "CONSOLE_UART2", "ADC0_DMA", "ADC1_DMA",
                    "CRC_HW", "COMMON_CRC16", "SYS_TIMER", "IAR_REDIRECT",
                    "ADC_CMD", "CMD_REPEAT", "UV5", "TARGET_HEX", "DEBUG"):
            with self.subTest(key=key):
                name = "CONFIG_" + key
                self.assertIn(name + "=y", PRESET)
                self.configure(PRESET.replace(name + "=y", name + "=1"))
                error = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn(name, error)

    def test_evb_rejects_malformed_optional_switches(self):
        for value in ("bad", "", "y ", "n ", " y", "0", "1"):
            with self.subTest(value=value):
                self.configure(PRESET + "\nCONFIG_DRIVER_UART7=" + value + "\n")
                error = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn("CONFIG_DRIVER_UART7", error)

    def test_evb_space_before_assignment(self):
        for assignment in ("CONFIG_DRIVER_ADC0 =1", "CONFIG_DRIVER_ADC0\t=bad"):
            with self.subTest(assignment=assignment):
                self.configure(PRESET.replace("CONFIG_DRIVER_ADC0=y", assignment))
                error = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn("Expected y or n for EVB build switch: CONFIG_DRIVER_ADC0", error)

    def test_evb_switch_header_matches_exactly(self):
        for replacement in ("", "#define CONFIG_ADC0_DMA 0", "#define CONFIG_ADC0_DMA 1 + 1",
                            "#define CONFIG_ADC0_DMA 1\n#define CONFIG_ADC0_DMA 0"):
            with self.subTest(replacement=replacement):
                self.configure(PRESET)
                text = self.header.read_text().replace("#define CONFIG_ADC0_DMA 1", replacement)
                self.header.write_text(text)
                error = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn("CONFIG_ADC0_DMA", error)
        self.configure(PRESET + "\nCONFIG_DRIVER_UART7=n\n")
        with self.header.open("a") as header:
            header.write("#define CONFIG_DRIVER_UART7 1\n")
        error = self.run_script("prj.py", "check", ".config", success=False)
        self.assertIn("CONFIG_DRIVER_UART7", error)

    def test_evb_accepts_disabled_switches_and_numeric_one(self):
        data = PRESET.replace("CONFIG_LIB_SHELL=y", "CONFIG_LIB_SHELL=n")
        data = data.replace("CONFIG_DRIVER_CAN3=y", "# CONFIG_DRIVER_CAN3 is not set")
        data = data.replace("CONFIG_CANIF_RX_QUEUE_SIZE=32", "CONFIG_CANIF_RX_QUEUE_SIZE=1")
        data = data.replace("CONFIG_CANIF_TX_QUEUE_SIZE=16", "CONFIG_CANIF_TX_QUEUE_SIZE=1")
        data = data.replace("CONFIG_CMD_WDT_MS=3000", "CONFIG_CMD_WDT_MS=1")
        data = data.replace("CONFIG_UART2_RXFIFO_SZ=128", "CONFIG_UART2_RXFIFO_SZ=1")
        data = data.replace("CONFIG_BOARD_NAME=\"CVM0146\"", "CONFIG_BOARD_NAME=\"EVB test\"")
        self.configure(data)
        self.run_script("prj.py", "check", ".config")

    def test_legacy_task_does_not_bypass_admission(self):
        self.configure(PRESET.replace("CONFIG_TASK_CVM0146_EVB=y", "CONFIG_TASK_TEST=y")
                       .replace("CONFIG_LIB_SHELL=y", "CONFIG_LIB_SHELL=1"))
        error = self.run_script("prj.py", "check", ".config", success=False)
        self.assertIn("CONFIG_TASK_TEST", error)

    def test_evb_queue_values_match_header(self):
        current = "CONFIG_CANIF_RX_QUEUE_SIZE=32"
        for bad in ("0", "-1", "036", "abc"):
            with self.subTest(bad=bad):
                self.configure(PRESET.replace(current, f"CONFIG_CANIF_RX_QUEUE_SIZE={bad}"))
                error = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn("positive decimal EVB queue size", error)
        self.configure(PRESET)
        self.config.write_text(PRESET.replace(current, "CONFIG_CANIF_RX_QUEUE_SIZE=64"))
        error = self.run_script("prj.py", "check", ".config", success=False)
        self.assertIn("Configuration mismatch: CONFIG_CANIF_RX_QUEUE_SIZE", error)

    def test_dbc_matrix_object_selection(self):
        make = shutil.which("mingw32-make") or shutil.which("make")
        self.assertIsNotNone(make, "GNU Make required")
        recipe = (
            "include .config\n"
            f"include {ROOT.as_posix()}/src/product.mk\n"
            f"include {ROOT.as_posix()}/src/mid/dbc/Makefile\n"
            "$(info bench=$(filter generated/,$(obj-y)))\n"
            "obj-y :=\n"
            f"include {ROOT.as_posix()}/src/tasks/cvm0146_evb/Makefile\n"
            "$(info evb=$(filter generated/,$(obj-y)))\n"
            "all: ;\n"
        )
        (self.work / "Makefile").write_text(recipe)
        for data, expected in ((PRESET, ["bench=", "evb=generated/"]),
                               (PRESET.replace("CONFIG_EVB_RTE=y", ""), ["bench=generated/", "evb="]),
                               ((ROOT / "configs/turn_lamp.config").read_text(), ["bench=", "evb="]),
                               ((ROOT / "configs/evb_body_demo.config").read_text(), ["bench=", "evb="])):
            self.config.write_text(data)
            actual = subprocess.check_output([make, "-s"], cwd=self.work, text=True)
            self.assertEqual(expected, actual.splitlines())

    def test_removed_backends_are_rejected(self):
        for key in ("CONFIG_LIB_LWIP", "CONFIG_DRIVER_RTC", "CONFIG_DRIVER_UART1",
                    "CONFIG_DRIVER_SPI2", "CONFIG_DRIVER_I2C1", "CONFIG_DRIVER_PWM3",
                    "CONFIG_DRIVER_DAC0", "CONFIG_DRIVER_UCPD1", "CONFIG_DRIVER_MAC",
                    "CONFIG_WITH_RTOS", "CONFIG_RTOS_TOS", "CONFIG_CONSOLE_NET",
                    "CONFIG_DRIVER_M24LR04E", "CONFIG_DRIVER_MCP23017",
                    "CONFIG_DRIVER_PWM_CMD", "CONFIG_LCD_1602", "CONFIG_LCD_JHD204A",
                    "CONFIG_LCD_ILI932X", "CONFIG_LCD_S6B33", "CONFIG_LCD_ILI9161",
                    "CONFIG_LCD_SSD1289", "CONFIG_CUSTOM_DISPLAY"):
            with self.subTest(key=key):
                self.configure(PRESET + f"\n{key}=y\n")
                self.assertIn(key, self.run_script("prj.py", "check", ".config", success=False))

    def test_retired_switch_in_header_only(self):
        self.configure(PRESET)
        with self.header.open("a") as header:
            header.write("#define CONFIG_WITH_RTOS 1\n")
        self.assertIn("CONFIG_WITH_RTOS", self.run_script("prj.py", "check", ".config", success=False))

    def check_driver_sources(self, root):
        # Inactive options count too. Dynamic expressions need project generation.
        manifests = list(root.rglob("Makefile"))
        self.assertTrue(manifests, f"No driver manifests under {root}")
        for manifest in manifests:
            for line in manifest.read_text().splitlines():
                rule = line.partition("#")[0].strip()
                if not rule.startswith("obj-"):
                    continue
                for obj in rule.partition("+=")[2].split():
                    if "$" in obj:
                        continue
                    path = manifest.parent / obj
                    if obj.endswith("/"):
                        child = path / "Makefile"
                        self.assertTrue(child.is_file(), f"{manifest}: missing {child}")
                    elif obj.endswith(".o"):
                        source = path.with_suffix(".c")
                        self.assertTrue(source.is_file(), f"{manifest}: missing {source}")

    def test_driver_object_sources(self):
        self.check_driver_sources(ROOT / "src/drivers")

    def test_inactive_driver_missing_files(self):
        manifest = self.work / "Makefile"
        for entry, missing in (("absent.o", "absent.c"), ("missing_bus/", "missing_bus/Makefile")):
            with self.subTest(entry=entry):
                manifest.write_text(f"obj-$(CONFIG_DRIVER_UNUSED) += {entry}\n")
                with self.assertRaises(AssertionError) as failure:
                    self.check_driver_sources(self.work)
                self.assertIn(str(self.work / missing), str(failure.exception))

    def test_command_objects(self):
        make = shutil.which("mingw32-make") or shutil.which("make")
        self.assertIsNotNone(make, "GNU Make required")
        folders = ["lib", "drivers/adc", "drivers/can", "drivers/crc",
                   "drivers/uart", "drivers/lcd",
                   "tasks/cvm0146_evb"]
        recipe = "include .config\n"
        for folder in folders:
            recipe += f"include {ROOT.as_posix()}/src/{folder}/Makefile\n"
        recipe += "$(info objects=$(obj-y))\nall: ;\n"
        (self.work / "Makefile").write_text(recipe)
        data = PRESET + "\nCONFIG_ADC_SCOPE=y\nCONFIG_DRIVER_LCD=y\n"
        for flag in ("CMD_JCAN", "UART_CMD_JLIN", "UART_CMD", "LCD_CMD"):
            data += f"CONFIG_{flag}=y\n"
        evb_flags = ("EVB_LIS_CMD", "EVB_RGB_CMD", "EVB_EEPROM_CMD")
        for disabled in ((), ("CAN_CMD",), ("LIB_SHELL",), ("CANIF_CMD",), evb_flags):
            cfg = data
            for flag in disabled:
                cfg = cfg.replace(f"CONFIG_{flag}=y", "")
            self.config.write_text(cfg)
            output = subprocess.check_output([make, "-s"], cwd=self.work, text=True)
            objects = output.split()
            shell = "LIB_SHELL" not in disabled
            self.assertEqual("can_cmd.o" in objects, shell and "CAN_CMD" not in disabled)
            self.assertEqual("comm_cmd.o" in objects, shell and "CANIF_CMD" not in disabled)
            self.assertEqual("evb_cmd.o" in objects, shell and disabled != evb_flags)
            self.assertIn("comm.o", objects)
            self.assertIn("evb_io.o", objects)
            for obj in ("shell/", "adc_cmd.o", "adc_scope.o", "crc_cmd.o", "can_jcmd.o",
                        "lin_jcmd.o", "uart_cmd.o", "lcd_cmd.o"):
                self.assertEqual(obj in objects, shell, obj)
            self.assertIn("can0_cvm0146.o", objects)
            self.assertIn("cvm0146_uart2.o", objects)


    def test_cold_probe_product_scope(self):
        generated = self.work / "project/evb_body_demo/generated"
        shutil.copytree(ROOT / "project/evb_body_demo/generated", generated)
        presets = ROOT / "configs"
        cold = (presets / "evb_body_demo_cold_probe.config").read_text(encoding="utf-8")
        for name in ("evb_body_demo.config", "evb_body_demo_managed.config",
                     "evb_body_demo_cold_probe.config"):
            with self.subTest(preset=name):
                self.configure((presets / name).read_text(encoding="utf-8"))
                self.run_script("prj.py", "check", ".config")

        for key in ("CONFIG_CAN_MANAGED", "CONFIG_DRIVER_CONSOLE", "CONFIG_CONSOLE_UART2",
                    "CONFIG_DRIVER_UART2", "CONFIG_IAR_REDIRECT", "CONFIG_DRIVER_RST"):
            with self.subTest(missing=key):
                self.configure(cold.replace(f"{key}=y", f"{key}=n"))
                msg = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn(key, msg)

        for name in ("cvm0146.config", "turn_lamp.config", "evb_body_demo.config",
                     "evb_body_demo_managed.config"):
            with self.subTest(forbidden_rst=name):
                self.configure((presets / name).read_text(encoding="utf-8") +
                               "\nCONFIG_DRIVER_RST=y\n")
                msg = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn("CONFIG_DRIVER_RST", msg)
        self.configure(cold.replace("CONFIG_DRIVER_RST=y\n", ""))
        self.assertIn("CONFIG_DRIVER_RST",
                      self.run_script("prj.py", "check", ".config", success=False))
        for value in ("", "1", "0", "bad", "y "):
            with self.subTest(rst_value=value):
                self.configure(cold.replace("CONFIG_DRIVER_RST=y", "CONFIG_DRIVER_RST=" + value))
                msg = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn("CONFIG_DRIVER_RST", msg)
        self.configure(cold + "\nCONFIG_DRIVER_RST=y\n")
        self.run_script("prj.py", "check", ".config", success=False)
        self.configure(cold)
        self.header.write_text(self.header.read_text().replace("#define CONFIG_DRIVER_RST 1", ""))
        self.assertIn("CONFIG_DRIVER_RST",
                      self.run_script("prj.py", "check", ".config", success=False))
        self.configure(cold)
        with self.header.open("a") as header:
            header.write("#define CONFIG_DRIVER_RST 1\n")
        self.assertIn("CONFIG_DRIVER_RST",
                      self.run_script("prj.py", "check", ".config", success=False))
        self.configure(PRESET)
        with self.header.open("a") as header:
            header.write("#define CONFIG_DRIVER_RST 1\n")
        self.assertIn("CONFIG_DRIVER_RST",
                      self.run_script("prj.py", "check", ".config", success=False))

        for key in ("CONFIG_LIB_SHELL", "CONFIG_DRIVER_FLASH", "CONFIG_FLASH_NVM",
                    "CONFIG_CONSOLE_UART0", "CONFIG_CONSOLE_UART1", "CONFIG_CAN_CMD",
                    "CONFIG_DRIVER_I2C0", "CONFIG_CONSOLE_NONE", "CONFIG_CONSOLE_MULTI",
                    "CONFIG_CONSOLE_LAST_ACTIVE", "CONFIG_CONSOLE_BRIDGE", "CONFIG_CONSOLE_FIFO",
                    "CONFIG_CONSOLE_NET", "CONFIG_CONSOLE_CAN"):
            with self.subTest(forbidden=key):
                self.configure(cold + f"\n{key}=y\n")
                msg = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn(key, msg)

        for watchdog in ("", "CONFIG_IWDG_INTERVAL=0", "CONFIG_IWDG_INTERVAL=3999"):
            with self.subTest(watchdog=watchdog):
                self.configure(cold.replace("CONFIG_IWDG_INTERVAL=4000", watchdog))
                msg = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn("CONFIG_IWDG_INTERVAL", msg)
        self.configure(cold)
        header = self.header.read_text().replace("#define CONFIG_IWDG_INTERVAL 4000",
                                                 "#define CONFIG_IWDG_INTERVAL 0")
        self.header.write_text(header)
        msg = self.run_script("prj.py", "check", ".config", success=False)
        self.assertIn("CONFIG_IWDG_INTERVAL", msg)

        for other in ("CONFIG_TASK_TEST", "CONFIG_TASK_TURN_LAMP", "CONFIG_TASK_CVM0146_EVB"):
            with self.subTest(other=other):
                self.configure(cold.replace("CONFIG_TASK_EVB_BODY_DEMO=y", f"{other}=y"))
                msg = self.run_script("prj.py", "check", ".config", success=False)
                self.assertIn(other if other == "CONFIG_TASK_TEST" else "COLD_PROBE", msg)
