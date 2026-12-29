from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from can_dbc.gui import WebApi
from can_dbc.hardware_export import export_hardware, render_hardware
from can_dbc.generator import generate
from can_dbc.project import load, plan
from can_dbc.session import Session


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
SRC = ROOT / "src"
EVB = SRC / "tasks/cvm0146_evb/config/cvm0146_evb.json"
BODY = ROOT / "project/evb_body_demo/config/evb_body_demo.json"
LAMP = ROOT / "project/turn_lamp/config/turn_lamp.json"
SPARSE = HERE / "product_b/project.json"


class ExportTest(unittest.TestCase):
    def test_body_product(self):
        with tempfile.TemporaryDirectory() as folder:
            product = plan(load(BODY), BODY.parent)
            product.output = Path(folder).resolve()
            generated = generate(product)
            for name in ("can_cfg.c", "can_cfg.h", "canif_cfg.c", "canif_cfg.h"):
                self.assertIn(name, generated)
                self.assertEqual((product.output / name).read_text(encoding="utf-8"),
                                 (BODY.parent.parent / "generated" / name).read_text(encoding="utf-8"))
            self.assertEqual(generate(product, check=True), [])
            original = product.frames
            product.frames = [row for row in original if row.direction != "rx"]
            with self.assertRaises(ValueError):
                generate(product)
            product.frames = original
            self.assertEqual(generate(product, check=True), [])

    def test_product_files_and_uds_switch(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            for project in (EVB, LAMP):
                product = plan(load(project), project.parent)
                self.assertEqual(generate(product, check=True), [])
            out = EVB.parent.parent / "generated"
            (base / "ulp").mkdir()
            (base / "ulp/sys.h").write_text(
                "#include <stddef.h>\n#include <stdint.h>\n#define CONFIG_CPU_CVM0146 1\n"
                "#define CONFIG_CANIF_RX_QUEUE_SIZE 8\n#define CONFIG_CANIF_TX_QUEUE_SIZE 8\n")
            for uds in (0, 1):
                exe = base / f"ports{uds}.exe"
                subprocess.run(["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                                f"-DCONFIG_UDS={uds}", "-I", base, "-I", out,
                                "-I", SRC / "include", "-I", SRC / "mid/canif",
                                out / "can_cfg.c", out / "canif_tables.c",
                                HERE / "evb_filters.c", "-o", exe], check=True)
                subprocess.run([exe], check=True, timeout=5)

    def test_reproducible_and_protected(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            doc = load(EVB)
            dest = export_hardware(doc, EVB, out, 5)
            before = {p.name: p.read_bytes() for p in dest.iterdir()}
            self.assertEqual(set(before), {"can_cfg.c", "can_cfg.h", "canif_cfg.c", "canif_cfg.h"})
            self.assertEqual(dest, export_hardware(doc, EVB, out, 5))
            with self.assertRaises(ValueError):
                export_hardware(doc, EVB, out, 4)
            self.assertEqual(list(out.iterdir()), [dest])
            self.assertNotEqual(dest, export_hardware(doc, EVB, out, 6))
            self.assertEqual(before, {p.name: p.read_bytes() for p in dest.iterdir()})
            manual = dest / "can_cfg.c"
            manual.write_bytes(b"manual")
            with self.assertRaises(ValueError):
                export_hardware(doc, EVB, out, 5)
            self.assertEqual(manual.read_bytes(), b"manual")
            with self.assertRaises(ValueError):
                export_hardware(doc, EVB, EVB.parent)

    def test_publish_failure(self):
        with tempfile.TemporaryDirectory() as folder:
            with patch.object(Path, "rename", side_effect=PermissionError):
                with self.assertRaises(PermissionError):
                    export_hardware(load(BODY), BODY, folder)
            self.assertFalse(list(Path(folder).iterdir()))

    def test_gui_export_and_unsaved_edits(self):
        session = Session(EVB)
        api = WebApi(session)
        with tempfile.TemporaryDirectory() as folder:
            with patch.object(api, "_pick_folder", return_value=folder):
                result = api.export_hardware(5, "auto")
                self.assertTrue((Path(result["folder"]) / "can_cfg.h").is_file())
                session.dirty = True
                self.assertIn("error", api.export_hardware(5, "auto"))

    def test_sparse_and_tx_only(self):
        files = render_hardware(load(SPARSE), SPARSE)
        self.assertIn(".bus = &can3, .channel = 3U", files["canif_cfg.c"])
        self.assertIn("CAN0_RX_STD_7DF", files["canif_cfg.c"])
        self.assertNotIn("&can1,", files["canif_cfg.c"])
        files = render_hardware(load(LAMP), LAMP)
        self.assertIn("CAN0_FILTER_COUNT 0U", files["can_cfg.h"])
        self.assertNotIn("can0_filters", files["can_cfg.c"])
        self.assertIn("CANIF_CFG_ROUTE_COUNT 0U", files["canif_cfg.h"])
        self.assertNotIn("comm_dbc_receive", files["canif_cfg.c"])

    @unittest.skipUnless(shutil.which("gcc"), "requires GCC")
    def test_compile_products_and_dispatch(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            (base / "ulp").mkdir()
            (base / "ulp/sys.h").write_text(
                "#include <stddef.h>\n#include <stdint.h>\n#define CONFIG_CPU_CVM0146 1\n"
                "#define CONFIG_CANIF_RX_QUEUE_SIZE 8\n#define CONFIG_CANIF_TX_QUEUE_SIZE 8\n"
                "uint32_t time_now_ms(void);\n")
            canif = SRC / "mid/canif"
            for project in (EVB, BODY, LAMP, SPARSE):
                with self.subTest(project=project):
                    out = export_hardware(load(project), project, base, 5)
                    cmd = ["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                           "-I", out, "-I", base, "-I", SRC / "include", "-I", canif,
                           out / "can_cfg.c", out / "canif_cfg.c"]
                    if project == EVB:
                        exe = base / "hardware.exe"
                        subprocess.run(cmd + [canif / "canif.c", canif / "can_buf_tx.c",
                                             canif / "can_buf_rx.c", HERE / "hardware_routes.c",
                                             "-o", exe], cwd=base, check=True)
                        subprocess.run([exe], cwd=base, check=True, timeout=5)
                    else:
                        subprocess.run(cmd + ["-c"], cwd=base, check=True)
