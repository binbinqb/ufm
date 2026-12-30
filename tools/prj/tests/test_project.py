"""生成器回归。只在临时工作区操作，不运行 Keil 或硬件。"""
from pathlib import Path
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
from api import WebApi
from project import make_plan, generate_project
import kconfig


def snapshot(folder):
    return {p.relative_to(folder): p.read_bytes() for p in folder.rglob("*") if p.is_file()}


class ProjectTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "中文 工作区"
        for path in ["tools/prj/catalog", "templates/common/cvm0146",
                     "templates/cvm0146_app", "templates/cvm0146_bootloader", "templates/cvm0146"]:
            shutil.copytree(HERE.parents[1] / path, self.root / path)
        self.cpu = self.root / "src/cpu/cvm0146"
        catalog = self.root / "tools/prj/catalog/cvm0146/platform.json"
        platform = json.loads(catalog.read_bytes())
        for source in platform["system"] + platform["startup"]:
            file = self.cpu / source
            file.parent.mkdir(parents=True, exist_ok=True)
            file.touch()
        catalog = json.loads((HERE / "catalog/modules.json").read_text(encoding="utf-8"))
        for item in catalog.values():
            for path in item["sources"]:
                file = self.root / path
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_bytes((HERE.parents[1] / path).read_bytes())
            for path in item["includes"]:
                (self.root / path).mkdir(parents=True, exist_ok=True)
        paired = json.loads((HERE / "catalog/cvm0146/paired.json").read_bytes())
        for key, sources in paired.items():
            for path in sources:
                if key == "includes":
                    (self.root / path).mkdir(parents=True, exist_ok=True)
                else:
                    (self.root / path).parent.mkdir(parents=True, exist_ok=True)
                    (self.root / path).touch()
        # Keep the pre-v3 cases against their actual v1/v2 creation and refresh.
        # Production WebApi still defaults to the current v3 templates.
        def legacy_plan(root, name, mode, role="cvm0146", enable=None):
            version = 1 if role == "cvm0146" else 2
            return make_plan(root, name, mode, role, enable, template_version=version)
        self.legacy = patch("api.make_plan", side_effect=legacy_plan)
        self.legacy.start()
        self.addCleanup(self.legacy.stop)
        self.api = WebApi(self.root)
        self.folder = self.root / "project/demo_a"
        self.config = self.folder / "config/project.config"

    def create(self, name="demo_a"):
        self.assertNotIn("error", self.api.preview(name, "new"))
        self.assertNotIn("error", self.api.generate(name, "new"))

    def test_roles_and_relocation(self):
        for role, start, size in [("cvm0146_bootloader", 0, 0x10000),
                                  ("cvm0146_app", 0x10000, 0xDF800)]:
            name = "demo_" + role
            self.assertNotIn("error", self.api.preview(name, "new", role))
            self.assertNotIn("error", self.api.generate(name, "new", role))
            folder = self.root / "project" / name
            xml = ET.parse(folder / (name + ".uvprojx"))
            self.assertEqual(len(xml.findall("Targets/Target")), 1)
            self.assertIn("--diag_error=6330", xml.findtext(".//LDads/Misc"))
            self.assertEqual(xml.findtext(".//BeforeMake/nStopB1X"), "2")
            self.assertEqual(xml.findtext(".//AfterMake/nStopA1X"), "2")
            macros = xml.findtext(".//Cads/VariousControls/Define").split(",")
            self.assertEqual("UFM_EVB_FLASH_BENCH=1" in macros, start == 0)
            self.assertIn("UDS_MAX_PAYLOAD_SIZE=258", macros)  # U6 Boot also uses shared UDS.
            self.assertIn("error", self.api.set_option(name, "CONFIG_DRIVER_CAN0", "n"))
            if start != 0:
                self.assertIsNotNone(xml.find(".//Group[GroupName='Diagnostics']//File[FileName='app_diag.c']"))
            else:
                self.assertIsNotNone(xml.find(".//Group[GroupName='Boot Upgrade']//File[FileName='boot_protocol.c']"))
            self.assertNotIn("error", self.api.set_option(name, "CONFIG_DRIVER_CRC", "y"))
            self.assertNotIn("error", self.api.preview(name, "refresh"))
            self.assertNotIn("error", self.api.generate(name, "refresh"))
            self.assertEqual(xml.findtext(".//ScatterFile"), ".\\linker\\" + role + ".sct")
            self.assertEqual(int(xml.findtext(".//IROM/StartAddress"), 16), start)
            self.assertEqual(int(xml.findtext(".//IROM/Size"), 16), size)
            files = [item.text for item in xml.findall(".//FileName")]
            self.assertEqual("system_cvm0146.c" in files, start == 0)
            for data in snapshot(folder).values():
                self.assertNotRegex(data, rb"\b[A-Za-z]:[\\/]")
        moved = self.root.rename(self.root.with_name("moved ufm"))
        api = WebApi(moved)
        for name in api.workspace()["projects"]:
            preview = api.preview(name, "refresh")
            self.assertEqual(preview["role"], name.removeprefix("demo_"))
            self.assertEqual(preview["changed"], [])

    def test_role_must_match_preview(self):
        self.assertIn("error", self.api.preview("demo_a", "new", "../app"))
        self.api.preview("demo_a", "new", "cvm0146_app")
        self.assertIn("error", self.api.generate("demo_a", "new", "cvm0146_bootloader"))
        self.assertFalse(self.folder.exists())

    def change_stack(self):
        data = self.config.read_bytes()
        self.config.write_bytes(data.replace(b"0x800", b"0x1000"))

    def test_no_side_effect_before_create(self):
        self.assertIn("error", self.api.generate("demo_a", "new"))
        plan = self.api.preview("demo_a", "new")
        self.assertEqual(len(plan["created"]) + len(plan["changed"]), 12)
        self.assertFalse(self.folder.parent.exists())

    def test_project_has_one_entry_and_relative_paths(self):
        self.create()
        xml = ET.parse(self.folder / "demo_a.uvprojx")
        self.assertEqual(xml.findtext(".//uAC6"), "1")
        self.assertIn("--diag_error=6330", xml.findtext(".//LDads/Misc"))
        files = xml.findall(".//FilePath")
        self.assertEqual(len(files), 5)
        self.assertEqual(len(xml.findall(".//File[FileName='main.c']")), 1)
        for field in files + xml.findall(".//ScatterFile"):
            path = Path(field.text.replace("\\", "/"))
            self.assertFalse(path.is_absolute())
            self.assertTrue((self.folder / path).is_file())
        for item in xml.findall(".//RunUserProg1") + xml.findall(".//RunUserProg2"):
            self.assertEqual(item.text, "0")

    def test_refresh_retains_user_files_and_other_product(self):
        self.create()
        self.create("demo_b")
        other = self.folder.parent / "demo_b"
        before = snapshot(other)
        for path in ["src/main.c", "board/board.c", "demo_a.uvoptx"]:
            (self.folder / path).write_bytes(b"handwritten")
        self.change_stack()
        self.assertEqual(self.api.preview("demo_a", "refresh")["stack"], 4096)
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertEqual(self.api.preview("demo_a", "refresh")["changed"], [])
        for path in ["src/main.c", "board/board.c", "demo_a.uvoptx"]:
            self.assertEqual((self.folder / path).read_bytes(), b"handwritten")
        self.assertEqual(snapshot(other), before)
        self.assertFalse((self.root / "build").exists())
        self.assertFalse((self.root / ".config").exists())

    def test_conflicts_and_bad_names(self):
        self.create()
        for name in ["demo_a", "../bad", "C:drive", "CON", "aux", "123", "demo a", "z"*49]:
            self.assertIn("error", self.api.preview(name, "new"), name)
        xml = self.folder / "demo_a.uvprojx"
        xml.write_bytes(b"changed")
        self.assertIn("手工修改", self.api.preview("demo_a", "refresh")["error"])
        self.assertEqual(xml.read_bytes(), b"changed")

    def test_recheck_before_write(self):
        self.create()
        self.api.preview("demo_a", "refresh")
        self.change_stack()
        self.assertIn("error", self.api.generate("demo_a", "refresh"))

    def test_rollback_when_second_replace_fails(self):
        self.create()
        self.change_stack()
        before = snapshot(self.folder)
        self.api.preview("demo_a", "refresh")
        replace = Path.replace

        def fail_sct(source, dest):
            if source.suffix == ".sct":
                raise PermissionError("occupied")
            return replace(source, dest)

        with patch.object(Path, "replace", fail_sct):
            self.assertIn("occupied", self.api.generate("demo_a", "refresh")["error"])
        self.assertEqual(snapshot(self.folder), before)

    def test_missing_required_template(self):
        self.create()
        before = snapshot(self.folder)
        (self.root / "templates/cvm0146/linker/cvm0146.sct.in").unlink()
        self.assertIn("error", self.api.preview("demo_a", "refresh"))
        self.assertEqual(snapshot(self.folder), before)

    def test_address_bounds(self):
        self.create()
        data = self.config.read_bytes()
        for size in [b"0x801", b"0x200", b"0xf000", b"1024"]:
            self.config.write_bytes(data.replace(b"0x800", size))
            self.assertIn("error", self.api.preview("demo_a", "refresh"))

    def test_add_source_and_reject_bad_path(self):
        self.create()
        file = self.folder / "project.json"
        doc = json.loads(file.read_bytes())
        (self.folder / "src/lamp.c").touch()
        doc["sources"].append("src/lamp.c")
        file.write_text(json.dumps(doc), encoding="utf8")
        self.assertIn("src/lamp.c", self.api.preview("demo_a", "refresh")["groups"]["Application"])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        for path in ["src/../board/board.c", "src/lamp.c", "src/startup.c", "src/lost.c"]:
            doc["sources"][-1] = path
            if path == "src/lamp.c":
                doc["sources"].append(path)
            file.write_text(json.dumps(doc), encoding="utf8")
            self.assertIn("error", self.api.preview("demo_a", "refresh"))

    def test_unknown_config_and_nonstandard_project(self):
        self.folder.mkdir(parents=True)
        self.assertIn("error", self.api.preview("demo_a", "refresh"))
        self.assertEqual(self.api.workspace()["projects"], [])
        self.create("demo_b")
        path = self.folder.parent / "demo_b/config/project.config"
        path.write_bytes(path.read_bytes() + b"CONFIG_FAKE=y\n")
        self.assertIn("error", self.api.preview("demo_b", "refresh"))

    def catalog_info(self):
        return self.api.catalog()["modules"]

    def test_gpio_module_and_config_header(self):
        self.assertEqual([m["key"] for m in self.catalog_info()], ["gpio", "crc", "time", "can0", "can1", "can2", "can3", "canif", "dbc"])
        preview = self.api.preview("demo_a", "new", enable=["CONFIG_MOD_GPIO"])
        self.assertEqual(preview["modules"], ["gpio"])
        self.assertEqual(preview["groups"]["UFM Drivers"], [
            "../../src/drivers/gpio/gpio_ulp.c",
            "../../src/drivers/gpio/gpio_cvm0146.c",
            "../../src/cpu/cvm0146/sdk/drivers/pins/pins_drv.c",
            "../../src/cpu/cvm0146/sdk/drivers/clock/clock_drv.c"])
        self.assertNotIn("error", self.api.generate("demo_a", "new", enable=["CONFIG_MOD_GPIO"]))
        header = (self.folder / "generated/ulp/config.h").read_text(encoding="utf-8")
        self.assertIn("#define CONFIG_MOD_GPIO 1", header)
        self.assertIn("CONFIG_MOD_GPIO=y", (self.folder / "config/project.config").read_text(encoding="utf-8"))
        xml = ET.parse(self.folder / "demo_a.uvprojx")
        self.assertIn(r"..\..\src\drivers\gpio\gpio_cvm0146.c",
                      [n.text for n in xml.findall(".//FilePath")])
        self.assertIn(r"..\..\src\include", xml.findtext(".//Cads/VariousControls/IncludePath"))
        self.assertEqual(self.api.preview("demo_a", "refresh")["changed"], [])
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_MOD_GPIO", "n"))
        removed = self.api.preview("demo_a", "refresh")
        self.assertEqual(removed["modules"], [])
        self.assertIn("generated/ulp/config.h", removed["changed"])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertNotIn("#define CONFIG_MOD_GPIO ",
                      (self.folder / "generated/ulp/config.h").read_text(encoding="utf-8"))
        xml = ET.parse(self.folder / "demo_a.uvprojx")
        self.assertNotIn(r"..\..\src\drivers\gpio\gpio_cvm0146.c",
                         [n.text for n in xml.findall(".//FilePath")])

    def test_gpio_standalone_only_and_seed_ownership(self):
        enable = ["CONFIG_MOD_GPIO"]
        for role in ("cvm0146_app", "cvm0146_bootloader"):
            self.assertNotIn("error", self.api.preview("demo_a", "new", role, enable))
        self.assertNotIn("error", self.api.preview("demo_a", "new", enable=enable))
        self.assertNotIn("error", self.api.generate("demo_a", "new", enable=enable))
        board = self.folder / "board/board.c"
        before = board.read_bytes() + b"/* user pin declaration */"
        board.write_bytes(before)
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_MOD_GPIO", "n"))
        self.assertNotIn("error", self.api.preview("demo_a", "refresh"))
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertEqual(board.read_bytes(), before)

    def test_time_standalone_only_and_shared_clock(self):
        time = "CONFIG_MOD_TIME"
        gpio = "CONFIG_MOD_GPIO"
        for role in ("cvm0146_app", "cvm0146_bootloader"):
            self.assertNotIn("error", self.api.preview("demo_a", "new", role, [time]))
        plan = self.api.preview("demo_a", "new", enable=[time])
        self.assertEqual(plan["groups"]["UFM Drivers"], [
            "../../src/drivers/time_cm4.c",
            "../../src/cpu/cvm0146/sdk/drivers/clock/clock_drv.c"])
        plan = self.api.preview("demo_a", "new", enable=[gpio, time])
        paths = plan["groups"]["UFM Drivers"]
        self.assertEqual(paths.count("../../src/cpu/cvm0146/sdk/drivers/clock/clock_drv.c"), 1)
        self.assertNotIn("error", self.api.generate("demo_a", "new", enable=[gpio, time]))
        header = self.folder / "generated/ulp/config.h"
        self.assertIn(b"#define CONFIG_MOD_TIME 1", header.read_bytes())
        board = self.folder / "board/board.c"
        before = board.read_bytes()
        self.assertNotIn("error", self.api.set_option("demo_a", time, "n"))
        plan = self.api.preview("demo_a", "refresh")
        self.assertNotIn("../../src/drivers/time_cm4.c", plan["groups"]["UFM Drivers"])
        self.assertIn("../../src/cpu/cvm0146/sdk/drivers/clock/clock_drv.c", plan["groups"]["UFM Drivers"])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertNotIn(b"CONFIG_MOD_TIME", header.read_bytes())
        self.assertEqual(before, board.read_bytes())

    def test_can_channels_and_canif_dependencies(self):
        channels = [f"CONFIG_DRIVER_CAN{i}" for i in range(4)]
        for i, opt in enumerate(channels):
            plan = self.api.preview("demo_a", "new", enable=[opt])
            self.assertEqual(plan["modules"], [f"can{i}"])
            paths = plan["groups"]["UFM Drivers"]
            self.assertIn(f"../../src/drivers/can/can{i}_cvm0146.c", paths)
            self.assertEqual(len(paths), 3)
            valid = self.api.preview("demo_a", "new", enable=[opt, "CONFIG_MOD_TIME", "CONFIG_CANIF"])
            self.assertIn("canif", valid["modules"])
        for invalid in (["CONFIG_CANIF"], ["CONFIG_MOD_TIME", "CONFIG_CANIF"], [channels[0], "CONFIG_CANIF"]):
            self.assertIn("error", self.api.preview("demo_a", "new", enable=invalid))
        for role in ("cvm0146_app", "cvm0146_bootloader"):
            self.assertNotIn("error", self.api.preview("demo_a", "new", role, [channels[0]]))
        enable = channels + ["CONFIG_MOD_TIME", "CONFIG_CANIF"]
        plan = self.api.preview("demo_a", "new", enable=enable)
        paths = plan["groups"]["UFM Drivers"]
        self.assertEqual(paths.count("../../src/cpu/cvm0146/sdk/drivers/clock/clock_drv.c"), 1)
        self.assertEqual(paths.count("../../src/cpu/cvm0146/sdk/drivers/flexcan/flexcan_drv.c"), 1)
        self.assertEqual(paths.count("../../src/mid/canif/canif.c"), 1)
        self.assertNotIn("error", self.api.generate("demo_a", "new", enable=enable))
        header = self.folder / "generated/ulp/config.h"
        self.assertIn(b"#define CONFIG_CANIF_RX_QUEUE_SIZE 32", header.read_bytes())
        self.assertIn(b"#define CONFIG_CANIF_TX_QUEUE_SIZE 16", header.read_bytes())
        before = self.config.read_bytes()
        self.config.write_bytes(before + b"CONFIG_CANIF_RX_QUEUE_SIZE=0\n")
        self.assertIn("error", self.api.preview("demo_a", "refresh"))
        self.config.write_bytes(before)
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_MOD_TIME", "n"))
        self.assertIn("error", self.api.preview("demo_a", "refresh"))
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_CANIF", "n"))
        for opt in channels:
            self.assertNotIn("error", self.api.set_option("demo_a", opt, "n"))
        preview = self.api.preview("demo_a", "refresh")
        self.assertEqual(preview["groups"]["UFM Drivers"], [])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        for opt in channels + ["CONFIG_CANIF ", "CONFIG_MOD_TIME"]:
            self.assertNotIn("#define " + opt, header.read_text("utf-8"))

    def test_crc_module_uses_software_sources_only(self):
        enable = ["CONFIG_DRIVER_CRC"]
        preview = self.api.preview("demo_a", "new", enable=enable)
        self.assertEqual(preview["modules"], ["crc"])
        self.assertEqual(preview["groups"]["UFM Drivers"], [
            "../../src/drivers/crc/crc.c",
            "../../src/lib/common/crc16.c",
            "../../src/lib/common/crc32.c"])
        self.assertNotIn("error", self.api.generate("demo_a", "new", enable=enable))
        header = self.folder / "generated/ulp/config.h"
        self.assertIn(b"#define CONFIG_DRIVER_CRC 1", header.read_bytes())
        self.assertNotIn(b"CONFIG_CRC_HW", header.read_bytes())
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_DRIVER_CRC", "n"))
        preview = self.api.preview("demo_a", "refresh")
        self.assertEqual(preview["groups"]["UFM Drivers"], [])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertNotIn(b"CONFIG_DRIVER_CRC", header.read_bytes())

    def test_kconfig_unmet_dependency_and_numeric_zero(self):
        self.root.mkdir(parents=True, exist_ok=True)
        sample = self.root / "test.Kconfig"
        sample.write_text('config BASE\n\tbool "Base"\n'
                          'config CHILD\n\tbool "Child"\n\tdepends on BASE\n'
                          'config ZERO\n\tint "Numeric zero"\n\tdefault 0\n',
                          encoding="utf-8")
        with patch.object(kconfig, "KCONFIG", sample):
            self.assertEqual(kconfig.evaluate(b""), {"CONFIG_ZERO": "0"})
            with self.assertRaisesRegex(ValueError, "CONFIG_CHILD"):
                kconfig.evaluate(b"CONFIG_CHILD=y\n")
            self.assertEqual(kconfig.evaluate(b"CONFIG_BASE=y\nCONFIG_CHILD=y\n"),
                             {"CONFIG_BASE": "1", "CONFIG_CHILD": "1", "CONFIG_ZERO": "0"})

    def test_kconfig_literals_and_stale_enable(self):
        self.assertIn("error", self.api.preview("demo_a", "new", enable=["CONFIG_FAKE"]))
        self.api.preview("demo_a", "new", enable=["CONFIG_MOD_GPIO"])
        self.assertIn("error", self.api.generate("demo_a", "new", enable=[]))
        self.assertFalse(self.folder.exists())
        self.create()
        for bad in [b"CONFIG_MOD_GPIO=maybe\n", b"CONFIG_CORE_MHZ=abc\n", b"CONFIG_STACK_SIZE=0x801\n"]:
            self.config.write_bytes((self.root / "templates/common/cvm0146/default.config").read_bytes() + bad)
            self.assertIn("error", self.api.preview("demo_a", "refresh"))

    def test_missing_module_source_blocks_preview(self):
        (self.root / "src/drivers/gpio/gpio_cvm0146.c").unlink()
        error = self.api.preview("demo_a", "new", enable=["CONFIG_MOD_GPIO"])["error"]
        self.assertIn("缺少模块源文件", error)
        self.assertFalse(self.folder.parent.exists())

    def test_pin_catalog_sort_and_functions(self):
        by_lqfp = self.api.pins_catalog("lqfp")["pins"]
        self.assertEqual(len(by_lqfp), 144)
        self.assertEqual([p["lqfp"] for p in by_lqfp], list(range(1, 145)))
        self.assertEqual(by_lqfp[0]["pin"], "PTE16")
        self.assertEqual(by_lqfp[-1]["pin"], "PTA8")
        self.assertIn("CAN0_TX", by_lqfp[7]["functions"])
        by_port = self.api.pins_catalog("port")["pins"]
        self.assertEqual(len(by_port), 144)
        self.assertEqual(by_port[0]["pin"], "PTA0")
        self.assertLess(by_port.index(next(p for p in by_port if p["pin"] == "PTB0")),
                        by_port.index(next(p for p in by_port if p["pin"] == "PTC0")))
        self.assertTrue(all(p["pin"].startswith("PT") for p in by_port[:128]))

    def test_pins_generate_header_text_and_remove(self):
        self.create()
        entry = {"lqfp": 8, "pin": "PTE5", "mux": "CAN0_TX"}
        self.assertNotIn("error", self.api.set_pins("demo_a", [entry]))
        self.assertEqual(self.api.get_pins("demo_a")["pins"],
                         [dict(entry, alias="", init="")])
        self.assertIn('#define BOARD_PIN_CAN0_TX "PTE5"', self.api.pins_text([entry], "define")["text"])
        self.assertIn("PTE5", self.api.pins_text([entry], "table")["text"])
        preview = self.api.preview("demo_a", "refresh")
        self.assertIn("generated/board/board_pins_cfg.h", preview["changed"])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        header = (self.folder / "generated/board/board_pins_cfg.h").read_text(encoding="utf-8")
        self.assertIn('#define BOARD_PIN_CAN0_TX "PTE5"', header)
        self.assertIn("#define BOARD_PIN_COUNT 1", header)
        self.assertEqual(self.api.preview("demo_a", "refresh")["changed"], [])
        self.assertNotIn("error", self.api.set_pins("demo_a", []))
        self.assertIn("generated/board/board_pins_cfg.h", self.api.preview("demo_a", "refresh")["changed"])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertFalse((self.folder / "generated/board/board_pins_cfg.h").exists())
        self.assertEqual(self.api.preview("demo_a", "refresh")["changed"], [])

    def standard_can(self):
        self.create()
        for opt in ("CONFIG_DRIVER_CAN0", "CONFIG_MOD_TIME", "CONFIG_CANIF"):
            self.assertNotIn("error", self.api.set_option("demo_a", opt, "y"))
        cfg = self.folder / "config/can"
        cfg.mkdir(parents=True)
        src = HERE.parents[1] / "src/mid/dbc/dbc_example.dbc"
        (cfg / "demo.dbc").write_bytes(src.read_bytes())
        doc = {"version": 1, "hardware_profile": "standard", "output": "../../generated/can",
               "buses": [{"channel": 0, "dbc": "demo.dbc", "node": "EVB"}]}
        entry = cfg / "can.json"
        entry.write_text(json.dumps(doc), encoding="utf-8")
        cli = self.root / "tools/can_dbc_tools"
        shutil.copytree(HERE.parents[1] / "tools/can_dbc_tools", cli,
                        ignore=shutil.ignore_patterns("__pycache__"))
        self.assertNotIn("error", self.api.preview("demo_a", "refresh"))
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_DBC", "y"))
        self.assertIn("error", self.api.preview("demo_a", "refresh"))
        subprocess.run([sys.executable, "-B", str(cli), "generate", str(entry)], check=True,
                       capture_output=True)
        return cfg, entry, cli, doc

    def test_can_outputs_are_read_only_and_grouped(self):
        cfg, entry, cli, doc = self.standard_can()
        can_dir = self.folder / "generated/can"
        source = can_dir / "dbc_generated_can0.c"
        extra = can_dir / "handwritten.c"
        extra.write_bytes(b"/* handwritten */")
        before = snapshot(can_dir)
        preview = self.api.preview("demo_a", "refresh")
        self.assertIn("generated/can/dbc_generated_can0.c", preview["groups"]["CAN & RTE"])
        self.assertNotIn("generated/can/handwritten.c", preview["groups"]["CAN & RTE"])
        self.assertNotIn("generated/can/dbc_generated_can0.c", preview["managed"])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertEqual(snapshot(can_dir), before)
        xml = ET.parse(self.folder / "demo_a.uvprojx")
        self.assertIn(r"generated\can\dbc_generated_can0.c", [n.text for n in xml.findall(".//FilePath")])
        self.assertIn(r"generated\can", xml.findtext(".//Cads/VariousControls/IncludePath"))
        original = source.read_bytes()
        source.write_bytes(original + b"\n")
        self.assertIn("error", self.api.preview("demo_a", "refresh"))
        source.write_bytes(original)
        self.assertNotIn("error", self.api.preview("demo_a", "refresh"))
        (cfg / "demo.dbc").write_bytes((cfg / "demo.dbc").read_bytes() + b"\n")
        self.assertIn("error", self.api.generate("demo_a", "refresh"))
        subprocess.run([sys.executable, "-B", str(cli), "generate", str(entry)], check=True,
                       capture_output=True)
        self.assertIn("error", self.api.generate("demo_a", "refresh"))
        self.assertNotIn("error", self.api.preview("demo_a", "refresh"))
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_DBC", "n"))
        self.assertNotIn("CAN & RTE", self.api.preview("demo_a", "refresh")["groups"])
        self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
        self.assertEqual(extra.read_bytes(), b"/* handwritten */")

    def test_can_standard_path_channel_and_transaction_gate(self):
        cfg, entry, cli, doc = self.standard_can()
        can_dir = self.folder / "generated/can"
        for change in ({"hardware_profile": "evb_body_demo"}, {"output": "../../../../outside"}):
            entry.write_text(json.dumps(dict(doc, **change)), encoding="utf-8")
            self.assertIn("error", self.api.preview("demo_a", "refresh"))
        entry.write_text(json.dumps(doc), encoding="utf-8")
        tx = can_dir / ".can-dbc-transaction"
        tx.mkdir()
        self.assertIn("error", self.api.preview("demo_a", "refresh"))
        tx.rmdir()
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_DRIVER_CAN1", "y"))
        self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_DRIVER_CAN0", "n"))
        self.assertIn("CAN0", self.api.preview("demo_a", "refresh")["error"])
        external = self.root / "outside.dbc"
        shutil.copy2(cfg / "demo.dbc", external)
        doc["buses"][0]["dbc"] = str(external)
        entry.write_text(json.dumps(doc), encoding="utf-8")
        self.assertIn("product directory", self.api.preview("demo_a", "refresh")["error"])

    def test_pins_reject_bad_entries(self):
        self.create()
        cases = [
            [{"lqfp": 8, "pin": "PTE4", "mux": "CAN0_TX"}],
            [{"lqfp": 8, "pin": "PTE5", "mux": "CAN9_TX"}],
            [{"lqfp": 8, "pin": "PTE5", "mux": "CAN0_TX"}, {"lqfp": 8, "pin": "PTE5", "mux": "PWM7"}],
            [{"lqfp": 8, "pin": "PTE5", "mux": "CAN0_TX"}, {"lqfp": 22, "pin": "PTA27", "mux": "CAN0_TX"}],
            [{"lqfp": 8, "pin": "PTE5", "mux": "CAN0_TX", "alias": "1bad"}],
            [{"lqfp": 8, "pin": "PTE5", "mux": "CAN0_TX", "init": "2"}],
        ]
        for items in cases:
            self.assertIn("error", self.api.set_pins("demo_a", items))
        self.assertEqual(self.api.get_pins("demo_a")["pins"], [])
        self.assertEqual(self.api.preview("demo_a", "refresh")["changed"], [])

    def test_current_three_roles_and_refresh(self):
        with patch("api.make_plan", side_effect=make_plan):
            for name, role, business in (("demo_a", "cvm0146", "app"),
                                         ("demo_app", "cvm0146_app", "app"),
                                         ("demo_boot", "cvm0146_bootloader", "bootloader")):
                result = self.api.preview(name, "new", role)
                self.assertEqual(result["version"], 3 if role == "cvm0146" else 4)
                self.assertNotIn("error", self.api.generate(name, "new", role))
                folder = self.root / "project" / name
                xml = ET.parse(folder / (name + ".uvprojx"))
                self.assertEqual(xml.findtext(".//OutputDirectory"), ".\\build\\obj\\")
                self.assertEqual(xml.findtext(".//ListingPath"), ".\\build\\obj\\")
                self.assertEqual(xml.findtext(".//ScatterFile"), ".\\link\\" + name + ".sct")
                self.assertEqual(xml.findtext(".//UpdateFlashBeforeDebugging"), "0")
                self.assertTrue((folder / "board/board_bsp.c").is_file())
                self.assertTrue((folder / "board/board_bsp.h").is_file())
                self.assertTrue((folder / business / "main.c").is_file())
                self.assertFalse((folder / "src").exists())
                self.assertFalse((folder / "linker").exists())
                self.assertFalse((folder / "obj").exists())
                groups = xml.findall(".//Groups/Group")
                self.assertEqual(groups[-1].findtext("GroupName"), business + "/main.c")
                self.assertEqual(len(groups[-1].findall("Files/File")), 1)
                self.assertTrue(all(g.findall("Files/File") for g in groups))
                paths = [p.text.replace("\\", "/") for p in xml.findall(".//FilePath")]
                self.assertEqual(len(paths), len(set(paths)))
                self.assertEqual(len(paths), len(set(Path(p).stem.lower() for p in paths)))
                self.assertTrue(all((folder / p).is_file() for p in paths))
                if role != "cvm0146":
                    self.assertIn("board/board_cfg.c", paths)
                    self.assertIn("board/board_can.c", paths)
                    self.assertFalse(any("src/boards/cvm0146_evb" in p for p in paths))
                    self.assertNotIn("src\\boards\\cvm0146_evb", xml.findtext(".//Cads/VariousControls/IncludePath"))
                    old_plan = make_plan(self.root, name + "_v3", "new", role, template_version=3)
                    generate_project(old_plan)
                    self.assertFalse(make_plan(self.root, name + "_v3", "refresh")["changes"])
                main = folder / business / "main.c"
                content = main.read_bytes() + b"/* user */\n"
                main.write_bytes(content)
                self.assertNotIn("error", self.api.preview(name, "refresh"))
                self.assertNotIn("error", self.api.generate(name, "refresh"))
                self.assertEqual(main.read_bytes(), content)
                self.assertEqual(self.api.preview(name, "refresh")["changed"], [])
                if name == "demo_app":
                    identity = folder / "project.json"
                    doc = json.loads(identity.read_bytes())
                    doc["debug_update_flash"] = True
                    identity.write_text(json.dumps(doc), encoding="utf-8")
                    self.assertNotIn("error", self.api.preview(name, "refresh"))
                    self.assertNotIn("error", self.api.generate(name, "refresh"))
                    self.assertEqual(ET.parse(folder / (name + ".uvprojx")).findtext(
                        ".//UpdateFlashBeforeDebugging"), "1")
                    self.assertIn("error", self.api.set_option(name, "CONFIG_DRIVER_CAN0", "n"))
            for option in ("CONFIG_DRIVER_CAN0", "CONFIG_MOD_TIME", "CONFIG_CANIF"):
                self.assertNotIn("error", self.api.set_option("demo_a", option, "y"))
            plan = self.api.preview("demo_a", "refresh")
            self.assertIn("src/drivers/can/", plan["groups"])
            self.assertIn("src/mid/canif/", plan["groups"])
            self.assertNotIn("UFM Drivers", plan["groups"])
            self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
            self.assertNotIn("error", self.api.set_option("demo_a", "CONFIG_CANIF", "n"))
            plan = self.api.preview("demo_a", "refresh")
            self.assertNotIn("src/mid/canif/", plan["groups"])
            self.assertIn("src/drivers/can/", plan["groups"])
            self.assertNotIn("error", self.api.generate("demo_a", "refresh"))
