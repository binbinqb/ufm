"""生成器回归。只在临时工作区操作，不运行 Keil 或硬件。"""
from pathlib import Path
import json
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
from api import WebApi


def snapshot(folder):
    return {p.relative_to(folder): p.read_bytes() for p in folder.rglob("*") if p.is_file()}


class ProjectTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "中文 工作区"
        for path in ["tools/prj/catalog", "templates/common/cvm0146", "templates/cvm0146"]:
            shutil.copytree(HERE.parents[1] / path, self.root / path)
        self.cpu = self.root / "src/cpu/cvm0146"
        catalog = self.root / "tools/prj/catalog/cvm0146/platform.json"
        platform = json.loads(catalog.read_bytes())
        for source in platform["system"] + platform["startup"]:
            file = self.cpu / source
            file.parent.mkdir(parents=True, exist_ok=True)
            file.touch()
        self.api = WebApi(self.root)
        self.folder = self.root / "project/demo_a"
        self.config = self.folder / "config/project.config"

    def create(self, name="demo_a"):
        self.assertNotIn("error", self.api.preview(name, "new"))
        self.assertNotIn("error", self.api.generate(name, "new"))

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
