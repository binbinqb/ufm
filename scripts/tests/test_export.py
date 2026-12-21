"""用最小工程检查 EVB 导出包的路径、版本和配置。"""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPTS = Path(__file__).resolve().parents[1]


class ExportTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.package = self.root / "export-src"
        self.project = self.package / "build/project.uvprojx"
        self.source = "src/tasks/cvm0146_evb/generated/dbc_bindings.c"
        self.xml = f"""<Project>
        <IncludePath>../build;../src/include</IncludePath>
        <ScatterFile>flash.sct</ScatterFile>
        <FilePath>../{self.source}</FilePath>
        <RunUserProg1>0</RunUserProg1></Project>"""
        self.write("build/project.uvprojx", self.xml)
        self.write("version.h", "v1")
        self.write(self.source, "/* bindings */")
        self.write("build/flash.sct", "/* layout */")
        self.write("src/include/ulp/sys.h", "/* sys */")
        self.write("build/ulp/config.h", "".join(
            f"#define CONFIG_{name} 1\n"
            for name in ("CPU_CVM0146", "TASK_CVM0146_EVB", "CANIF", "DBC", "EVB_RTE")
        ))

    def write(self, name, content):
        path = self.package / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")

    def check(self, valid, *options):
        result = subprocess.run(
            [sys.executable, SCRIPTS / "check_evb_export.py", self.package, *options],
            capture_output=True, text=True
        )
        self.assertEqual(result.returncode == 0, valid, result.stderr)

    def test_manifest_detects_missing_header_and_modified_input(self):
        header = self.package / "src/include/ulp/sys.h"
        config = "config/product data.json"
        self.write(config, "{}")
        entries = []
        for path in self.package.rglob("*"):
            if path.is_file():
                digest = hashlib.sha256(path.read_bytes()).hexdigest()
                entries.append(f"{digest} {path.relative_to(self.package).as_posix()}")
        self.write("SOURCE_SHA256.txt", "\n".join(entries))
        self.check(True, "--manifest")
        self.write(config, "changed")
        self.check(False, "--manifest")
        self.write(config, "{}")
        header.unlink()
        self.check(False, "--manifest")

    def test_manifest_rejects_missing_duplicate_and_external_entries(self):
        self.check(False, "--manifest")
        digest = hashlib.sha256(self.project.read_bytes()).hexdigest()
        entry = f"{digest} build/project.uvprojx\n"
        (self.root / "outside").write_bytes(self.project.read_bytes())
        for extra in (entry, f"{digest} ../outside"):
            self.write("SOURCE_SHA256.txt", entry + extra)
            self.check(False, "--manifest")

    def test_missing_source(self):
        self.check(True)
        (self.package / self.source).unlink()
        self.check(False)

    def test_external_path_and_hook(self):
        for xml in (self.xml.replace("flash.sct", "../../flash.sct"),
                    self.xml.replace(">0<", "> 1 <"),
                    self.xml.replace(">0<", ">1<")):
            self.write("build/project.uvprojx", xml)
            self.check(False)

    def test_export_headers_excludes_only_legacy_config(self):
        for name in ("ulp/sys.h", "ulp/config.h", "other/config.h"):
            path = self.root / "src/include" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("test")
        subprocess.run([
            sys.executable, SCRIPTS / "prj.py", "headers", "export-src",
            "src/include", "src/include/ulp/config.h"
        ], cwd=self.root, check=True)
        self.assertTrue((self.package / "src/include/other/config.h").is_file())
        self.check(True)
        self.write("src/include/ulp/config.h", "wrong platform")
        self.check(False)
