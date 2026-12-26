"""Exercise CVM0146 admission via the real CLI and isolated build entrypoints."""
from copy import deepcopy
from hashlib import sha256
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tkinter
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
PRESETS = (
    "cvm0146.config", "turn_lamp.config", "evb_body_demo.config",
    "evb_body_demo_managed.config", "evb_body_demo_cold_probe.config",
)
EVB = (ROOT / "configs" / PRESETS[0]).read_text(encoding="utf-8")
OLD_DEFAULT = Path(__file__).with_name("legacy_stm8l_defconfig.fixture")
PLATFORM = ("CONFIG_CORE_CM4", "CONFIG_CPU_CVM0146", "CONFIG_UV5",
            "CONFIG_TASK_CVM0146_EVB")
ENV = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", PYTHONUTF8="1")


def check_run(test, args, cwd, success=True, env=None, timeout=120):
    result = subprocess.run(
        [str(arg) for arg in args], cwd=cwd, env=ENV if env is None else env,
        capture_output=True, timeout=timeout,
    )
    output = (result.stdout + result.stderr).decode("utf-8", errors="replace")
    test.assertEqual(result.returncode == 0, success,
                     f"{args}: {result.returncode}\n{output}")
    return output


def digest_tree(root):
    return {p.relative_to(root).as_posix(): sha256(p.read_bytes()).hexdigest()
            for p in root.rglob("*") if p.is_file()}


class PlatformConfigTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="ufm-platform-config-")
        self.addCleanup(temp.cleanup)
        self.work = Path(temp.name)
        self.config = self.work / ".config"
        self.header = self.work / "autoconfig.h"
        self.env_file = self.work / "make.env"

    def cli(self, name, *args, success=True):
        return check_run(self, (sys.executable, "-B", ROOT / "scripts" / name, *args),
                         self.work, success)

    def configure(self, text):
        self.config.write_text(text, encoding="utf-8")
        self.cli("tkconfig/cfgc.py", ".config", "autoconfig.h")

    def active_files(self):
        return [p.read_bytes() if p.is_file() else None
                for p in (self.config, self.header, self.env_file)]

    def select(self, name, success=True):
        return self.cli("prj.py", "cfg", name, success=success)

    def test_five_presets_and_all_archived_selections(self):
        shutil.copytree(ROOT / "configs", self.work / "configs")
        for product in ("turn_lamp", "evb_body_demo"):
            shutil.copytree(ROOT / "project" / product / "generated",
                            self.work / "project" / product / "generated")
        for name in PRESETS:
            with self.subTest(name=name):
                self.select(name)
                self.assertFalse(self.header.exists())
                self.cli("tkconfig/cfgc.py", ".config", "autoconfig.h")
                self.cli("prj.py", "check", ".config")
                expected = (ROOT / "configs" / name).read_bytes()
                self.assertEqual(self.config.read_bytes(), expected)
        self.assertEqual(sorted(p.name for p in (ROOT / "configs").rglob("*.config")),
                         sorted(PRESETS))
        fixtures = ROOT / "scripts/tests/legacy_configs"
        shutil.copytree(fixtures, self.work / "configs", dirs_exist_ok=True)
        archive = sorted(fixtures.rglob("*.config"))
        self.assertEqual(len(archive), 41)
        legacy = self.work / "configs/old_defconfig.config"
        self.assertEqual(sha256(OLD_DEFAULT.read_bytes()).hexdigest(),
                         "90cc23b90b81b42b018810012a4aaf8faf6f9068f8a126769b825f40afb8b1e3")
        shutil.copyfile(OLD_DEFAULT, legacy)
        original = self.active_files()
        for old in [*archive, legacy]:
            with self.subTest(old=old.name):
                self.select(old.name, success=False)
                self.assertEqual(original, self.active_files())

    def test_platform_switches_and_literal_config_syntax(self):
        self.configure(EVB)
        self.env_file.write_text("AUTOCONFIG_FILE = configs/cvm0146.config\n")
        self.cli("prj.py", "check", ".config")
        variants = []
        for key in PLATFORM:
            for val in ("", "n", "1", "0", "y ", "unknown"):
                replacement = f"{key}={val}" if val else ""
                variants.append((key + ":" + repr(val), EVB.replace(f"{key}=y", replacement)))
            variants.append((key + ":duplicate", EVB + f"\n{key}=y\n"))
        for key in ("CONFIG_CPU_STM8L", "CONFIG_CORE_CM0", "CONFIG_CORE_CM3",
                    "CONFIG_CPU_UNKNOWN", "CONFIG_CORE_UNKNOWN", "CONFIG_TASK_UNKNOWN",
                    "CONFIG_TASK_TEST", "CONFIG_TASK_BCM", "CONFIG_IAR", "CONFIG_GCC",
                    "CONFIG_TASK_TURN_LAMP", "CONFIG_TASK_EVB_BODY_DEMO"):
            variants.append((key, EVB + f"\n{key}=y\n"))
        variants += [
            ("override", EVB + "\noverride CONFIG_CPU_STM8L := y\n"),
            ("include", EVB + "\ninclude other.mk\n"),
            ("append", EVB + "\nCONFIG_TASK_BCM += y\n"),
            ("expansion", EVB.replace("CONFIG_CPU_CVM0146=y",
                                      "CONFIG_CPU_CVM0146=$(OTHER)")),
            ("continuation", EVB + "\nCONFIG_CPU_STM8L=y" + "\\" + "\n"),
            ("comment-continuation", EVB.replace("CONFIG_TASK_CVM0146_EVB=y",
                "# hidden make assignment" + "\\" + "\nCONFIG_TASK_CVM0146_EVB=y")),
        ]
        (self.work / "configs").mkdir()
        bad = self.work / "configs/bad.config"
        for label, text in variants:
            with self.subTest(label=label):
                self.configure(EVB)
                self.config.write_text(text, encoding="utf-8")
                before = self.active_files()
                self.cli("prj.py", "check", ".config", success=False)
                self.assertEqual(before, self.active_files())
                self.configure(EVB)
                bad.write_text(text, encoding="utf-8")
                before = self.active_files()
                self.select("bad.config", success=False)
                self.assertEqual(before, self.active_files())
        # Historic disabled declarations do not select historic targets.
        self.configure(EVB + "\nCONFIG_CPU_STM8L=n\nCONFIG_TASK_TEST=n\nCONFIG_IAR=n\n")
        self.cli("prj.py", "check", ".config")
        self.assertIn("#define CONFIG_IAR_REDIRECT 1", self.header.read_text())
        self.assertIn("#define CONFIG_CORE_MHZ 120", self.header.read_text())

    def test_clock_and_memory_config_contract(self):
        (self.work / "configs").mkdir()
        selected = self.work / "configs/selected.config"
        selected.write_text(EVB, encoding="utf-8")
        self.env_file.write_text("AUTOCONFIG_FILE = configs/selected.config\n")
        fixed = {"CONFIG_HSE_VALUE": "16000000", "CONFIG_LSE_VALUE": "32768",
                 "CONFIG_CORE_MHZ": "120"}
        memory = {"CONFIG_STACK_SIZE": "800", "CONFIG_HEAP_SIZE": "1000"}
        variants = []
        for key, value in fixed.items():
            for invalid in ("", "60", value + " ", value + "+0", value + ",_USE_EXT_OSC_"):
                variants.append((key, EVB.replace(key + "=" + value, key + "=" + invalid)))
            variants.extend(((key, EVB.replace(key + "=" + value, "")),
                             (key, EVB + f"\n{key}={value}\n")))
        for key in ("CONFIG_WITH_HSE", "CONFIG_WITH_LSE"):
            for invalid in ("y", "0", "1", "bad", "n "):
                variants.append((key, EVB + f"\n{key}={invalid}\n"))
            variants.append((key, EVB + f"\n{key}=n\n{key}=n\n"))
        for key, value in memory.items():
            for invalid in ("", "0x800", "0x1000", "xyz", "8 00", value + " ",
                            value + ",_USE_EXT_OSC_", value + "+0"):
                variants.append((key, EVB.replace(key + "=" + value, key + "=" + invalid)))
            variants.extend(((key, EVB.replace(key + "=" + value, "")),
                             (key, EVB + f"\n{key}={value}\n")))
        for key, data in variants:
            with self.subTest(key=key, data=data):
                self.configure(EVB)
                self.config.write_text(data, encoding="utf-8")
                before = self.active_files()
                self.assertIn(key, self.cli("prj.py", "check", ".config", success=False))
                self.assertEqual(before, self.active_files())
                before_preset = selected.read_bytes()
                self.cli("prj.py", "save-config", ".config", success=False)
                self.assertEqual(before_preset, selected.read_bytes())
                self.configure(EVB)
                bad = self.work / "configs/bad.config"
                bad.write_text(data, encoding="utf-8")
                before = self.active_files()
                self.assertIn(key, self.select("bad.config", success=False))
                self.assertEqual(before, self.active_files())

        # Exercise both legitimate numeric header formats without changing capacity.
        for key, value in fixed.items() | memory.items():
            for invalid in ("", "60", value + "+0", value + ",_USE_EXT_OSC_",
                            value + "\n#define " + key + " " + value):
                with self.subTest(key=key, header=invalid):
                    self.configure(EVB)
                    text = self.header.read_text().replace("#define " + key + " " + value,
                                                           "#define " + key + " " + invalid)
                    self.header.write_text(text, encoding="utf-8")
                    self.assertIn(key, self.cli("prj.py", "check", ".config", success=False))
            self.configure(EVB)
            self.header.write_text(self.header.read_text().replace("#define " + key + " " + value, ""),
                                   encoding="utf-8")
            self.cli("prj.py", "check", ".config", success=False)
        for key in ("CONFIG_WITH_HSE", "CONFIG_WITH_LSE"):
            for value in ("0", "1"):
                self.configure(EVB)
                with self.header.open("a") as file:
                    file.write(f"#define {key} {value}\n")
                self.cli("prj.py", "check", ".config", success=False)

        # Tk uses a separating space before its parentheses; a function-like
        # macro with the same apparent value is not a valid generated literal.
        for key, value in (("CONFIG_CORE_MHZ", "120"), ("CONFIG_HSE_VALUE", "16000000")):
            self.configure(EVB)
            text = self.header.read_text().replace(f"#define {key} {value}", f"#define {key}({value})")
            self.header.write_text(text, encoding="utf-8")
            self.assertIn(key, self.cli("prj.py", "check", ".config", success=False))

        data = EVB.replace("CONFIG_STACK_SIZE=800", "CONFIG_STACK_SIZE=9a0")
        data = data.replace("CONFIG_HEAP_SIZE=1000", "CONFIG_HEAP_SIZE=1B00")
        self.configure(data + "\nCONFIG_WITH_HSE=n\nCONFIG_WITH_LSE=n\n")
        self.cli("prj.py", "check", ".config")
        self.cli("prj.py", "save-config", ".config")
        self.assertEqual(selected.read_bytes(), self.config.read_bytes())

    def test_header_platform_consistency(self):
        for key in PLATFORM:
            for invalid in ("", f"#define {key} 0", f"#define {key} 1 + 1",
                            f"#define {key} 1\n#define {key} 1"):
                with self.subTest(key=key, invalid=invalid):
                    self.configure(EVB)
                    header = self.header.read_text().replace(f"#define {key} 1", invalid)
                    self.header.write_text(header)
                    before = self.active_files()
                    self.cli("prj.py", "check", ".config", success=False)
                    self.assertEqual(before, self.active_files())
        for key in ("CONFIG_CPU_STM8L", "CONFIG_CORE_CM3", "CONFIG_TASK_TEST", "CONFIG_IAR",
                    "CONFIG_GCC", "CONFIG_CPU_UNKNOWN", "CONFIG_TASK_TURN_LAMP"):
            for value in (0, 1):
                with self.subTest(key=key, value=value):
                    self.configure(EVB)
                    with self.header.open("a") as output:
                        output.write(f"#define {key} {value}\n")
                    before = self.active_files()
                    self.cli("prj.py", "check", ".config", success=False)
                    self.assertEqual(before, self.active_files())
        for statement in ("#undef CONFIG_CPU_CVM0146", "#undef CONFIG_IAR_REDIRECT",
                          "#if 0\n#undef CONFIG_TASK_CVM0146_EVB\n#endif",
                          '#include "other.h"'):
            with self.subTest(statement=statement):
                self.configure(EVB)
                with self.header.open("a") as output:
                    output.write(statement + "\n")
                before = self.active_files()
                self.cli("prj.py", "check", ".config", success=False)
                self.assertEqual(before, self.active_files())
        self.configure(EVB + "\nCONFIG_CPU_STM8L=n\nCONFIG_IAR=n\n")
        with self.header.open("a") as output:
            output.write("#undef CONFIG_CPU_STM8L\n#undef CONFIG_IAR\n")
        self.cli("prj.py", "check", ".config")

    def test_xconfig_store_cannot_overwrite_archive(self):
        # Evaluate the actual Tcl callback in a non-GUI Tcl interpreter.
        # The former callback accepted global loadfile and directly wrote it.
        header = (ROOT / "scripts/tkconfig/header.tk").read_text(encoding="utf-8")
        lines = header.splitlines(True)
        begin = next(i for i, line in enumerate(lines)
                     if line.startswith("proc write_config_file "))
        tcl = tkinter.Tcl()
        command = ""
        for line in lines[begin:]:
            command += line
            if int(tcl.call("info", "complete", command)):
                break
        tcl.eval(command)
        archived = self.work / "old.config"
        archived.write_bytes(OLD_DEFAULT.read_bytes())
        before = archived.read_bytes()
        tcl.setvar("loadfile", archived.as_posix())
        rc = tcl.eval("catch {write_config_file .dummy} error_text")
        self.assertEqual(rc, "1")
        self.assertIn("Save and Exit", tcl.getvar("error_text"))
        self.assertEqual(before, archived.read_bytes())

    def test_actual_tk_numeric_header_format(self):
        for product in ("turn_lamp", "evb_body_demo"):
            shutil.copytree(ROOT / "project" / product / "generated",
                            self.work / "project" / product / "generated")
        # Invoke the real Tcl formatter headlessly; this is not a GUI test.
        tcl = tkinter.Tcl()
        lines = (ROOT / "scripts/tkconfig/header.tk").read_text(encoding="utf-8").splitlines(True)
        begin = next(i for i, line in enumerate(lines) if line.startswith("proc write_int "))
        command = ""
        for line in lines[begin:]:
            command += line
            if int(tcl.call("info", "complete", command)):
                break
        tcl.eval(command)
        paths = (self.work / "tk-make", self.work / "tk-header")
        keys = ("CONFIG_CANIF_RX_QUEUE_SIZE", "CONFIG_CANIF_TX_QUEUE_SIZE",
                "CONFIG_IWDG_INTERVAL")
        for name in PRESETS:
            with self.subTest(preset=name):
                data = (ROOT / "configs" / name).read_text(encoding="utf-8")
                self.configure(data)
                settings = dict(line.split("=", 1) for line in data.splitlines()
                                if line.startswith("CONFIG_") and "=" in line)
                m, h = (tcl.call("open", path.as_posix(), "w") for path in paths)
                try:
                    for key in keys:
                        if key in settings:
                            tcl.call("write_int", m, h, key, settings[key], 1)
                finally:
                    tcl.call("close", m)
                    tcl.call("close", h)
                tk_lines = paths[1].read_text().splitlines()
                before = self.header.read_text().replace("#pragma once", "#define AUTOCONF_INCLUDED")
                for line in tk_lines:
                    key = line.split()[1]
                    before = before.replace(f"#define {key} {settings[key]}", line)
                self.header.write_text(before, encoding="utf-8")
                self.cli("prj.py", "check", ".config")
                test_keys = list(keys[:2])
                if name == PRESETS[-1]:
                    test_keys.append(keys[-1])
                for key in test_keys:
                    if key not in settings:
                        continue
                    for invalid in (f"({int(settings[key]) + 1})", f"({settings[key]}+0)"):
                        with self.subTest(key=key, invalid=invalid):
                            broken = before.replace(f"#define {key} ({settings[key]})",
                                                    f"#define {key} {invalid}")
                            self.assertNotEqual(broken, before)
                            self.header.write_text(broken, encoding="utf-8")
                            self.cli("prj.py", "check", ".config", success=False)


class NativePlatformTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory(prefix="ufm-native-platform-")
        cls.addClassCleanup(temp.cleanup)
        cls.work = Path(temp.name)
        # The native Make execution can write only under this isolated checkout.
        for name in ("src", "scripts", "configs", "project"):
            shutil.copytree(ROOT / name, cls.work / name,
                            ignore=shutil.ignore_patterns("__pycache__", "obj", "*.pyc"))
        (cls.work / "templates").mkdir()
        shutil.copyfile(ROOT / "templates/Makefile", cls.work / "templates/Makefile")
        shutil.copytree(ROOT / "templates/cvm0146-uv5", cls.work / "templates/cvm0146-uv5")
        for name in ("Makefile", "defconfig"):
            shutil.copyfile(ROOT / name, cls.work / name)
        version = ROOT / "version.h"
        if version.is_file():
            shutil.copyfile(version, cls.work / version.name)
        else:
            (cls.work / version.name).write_text(
                '#define CONFIG_VERSION "UFM-HOST-fixture"\n', encoding="ascii")
        cls.make_exe = shutil.which("mingw32-make") or shutil.which("make")
        assert cls.make_exe, "GNU Make required"
        bash = Path(shutil.which("bash") or "missing-bash")
        if os.name == "nt":
            git = shutil.which("git")
            if git:
                for parent in Path(git).resolve().parents:
                    candidate = parent / "bin/bash.exe"
                    if candidate.is_file():
                        bash = candidate
                        break
        assert bash.is_file(), "Git Bash (Windows) or Bash required"
        cls.shell = bash.as_posix()
        cls.native_env = dict(ENV, MSYS2_ARG_CONV_EXCL="*", SOURCE_DATE_EPOCH="1760000000")
        git_usr = bash.parent.parent / "usr/bin"
        if git_usr.is_dir():
            cls.native_env["PATH"] = str(git_usr) + os.pathsep + ENV["PATH"]

    def tool(self, name, *args, success=True):
        return check_run(self, [sys.executable, "-B", self.work / "scripts" / name, *args],
                         self.work, success=success, env=self.native_env)

    def configure(self, preset=PRESETS[0]):
        self.tool("prj.py", "cfg", preset)
        self.tool("tkconfig/cfgc.py", ".config", "autoconfig.h")
        self.tool("prj.py", "check", ".config")

    def make(self, *args, success=True, env=None):
        return check_run(self,
                         [self.make_exe, f"SHELL={self.shell}",
                          f"TOP_DIR={self.work.as_posix()}", "PYTHON=python", *args],
                         self.work, success=success,
                         env=self.native_env if env is None else env, timeout=300)

    def test_rejected_make_entrypoints_preserve_build(self):
        self.configure()
        build = self.work / "build"
        build.mkdir(exist_ok=True)
        (build / "keep").write_bytes(b"existing target must remain\n")
        baseline = digest_tree(build)
        other_build = self.work / "other_build"
        other_build.mkdir(exist_ok=True)
        (other_build / "keep").write_bytes(b"alternate destination")
        other_project = self.work / "other.uvprojx"
        other_project.write_bytes(b"alternate project")
        other_icf = self.work / "other.icf"
        other_icf.write_bytes(b"alternate scatter")
        decoy_before = (digest_tree(other_build), other_project.read_bytes(), other_icf.read_bytes())
        commands = [
            ("prj", "CONFIG_USE_STDPERIPH=y"),
            ("prj", "CONFIG_CPU_STM8L=y"), ("prj", "CONFIG_IAR=y"),
            ("prj", "CONFIG_TASK_BCM=y"), ("prj", "CONFIG_CORE_CM4=y"),
            ("prj", "CONFIG_DRIVER_CAN0=n"), ("prj", "CONFIG_CAN_MANAGED=y"),
            ("prj", "CONFIG_IAR_REDIRECT=n"), ("prj", "CONFIG_DRIVER_RST=y"),
            ("prj", "CONFIG_HSE_VALUE=8000000"), ("prj", "CONFIG_LSE_VALUE=32000"),
            ("prj", "CONFIG_CORE_MHZ=60"), ("prj", "CONFIG_WITH_HSE=y"),
            ("prj", "CONFIG_WITH_LSE=y"), ("prj", "def-y=_USE_EXT_OSC_"),
            ("prj", "def-y="),
            ("prj", "M=src/cpu/stm8l/"), ("prj", "TARGET=SRC"),
            ("prj", "AUTOCONFIG_MAKE_FILE=other.config"),
            ("prj", "AUTOCONFIG_HEAD_FILE=other.h"),
            ("prj", f"TOP_DIR={(self.work/'wrong').as_posix()}"),
            ("prj", "BLD_DIR=other_build"), ("prj", "BLD_EWP=other.uvprojx"),
            ("prj", "BLD_ICF=other.icf"), ("prj", "TMPL_DIR=other_build"),
            *[(target,) for target in (
                "prj_add", "prj_copy", "prj_clr", "prj_cfg", "prj_inc",
                "cfg_stack", "prj_cfg_iar", "prj_cfg_uv5")],
        ]
        shutil.copyfile(self.work / ".config", self.work / "other.config")
        shutil.copyfile(self.work / "autoconfig.h", self.work / "other.h")
        for args in commands:
            with self.subTest(args=args):
                self.make(*args, success=False)
                self.assertEqual(baseline, digest_tree(build))
                self.assertEqual(decoy_before, (digest_tree(other_build),
                                               other_project.read_bytes(), other_icf.read_bytes()))
        for key in ("CONFIG_CPU_STM8L", "CONFIG_IAR", "CONFIG_TASK_BCM"):
            with self.subTest(environment=key):
                env = dict(self.native_env, **{key: "y"})
                self.make("prj", success=False, env=env)
                self.assertEqual(baseline, digest_tree(build))
        for key, val in (("CONFIG_DRIVER_CAN0", "n"),
                         ("CONFIG_CAN_MANAGED", "y"), ("CONFIG_IAR_REDIRECT", "n"),
                         ("CONFIG_DRIVER_RST", "y")):
            with self.subTest(environment_override=key):
                self.make("-e", "prj", success=False, env=dict(self.native_env, **{key: val}))
                self.assertEqual(baseline, digest_tree(build))
        for option in ((), ("-e",)):
            for value in ("", "_USE_EXT_OSC_"):
                self.make(*option, "prj", success=False,
                          env=dict(self.native_env, **{"def-y": value}))
                self.assertEqual(baseline, digest_tree(build))
        for key, value in (("CONFIG_HSE_VALUE", "8000000"), ("CONFIG_LSE_VALUE", "32000"),
                           ("CONFIG_CORE_MHZ", "60"), ("CONFIG_WITH_HSE", "y"),
                           ("CONFIG_WITH_LSE", "y")):
            self.make("-e", "prj", success=False, env=dict(self.native_env, **{key: value}))
            self.assertEqual(baseline, digest_tree(build))
        config = self.work / ".config"
        header = self.work / "autoconfig.h"
        config.write_bytes(OLD_DEFAULT.read_bytes())
        self.tool("tkconfig/cfgc.py", ".config", "autoconfig.h")
        self.make("prj", success=False)
        self.assertEqual(baseline, digest_tree(build))
        self.configure()
        env_file = self.work / "make.env"
        for line in ("CONFIG_CPU_STM8L=y", "CONFIG_TASK_BCM=y", "include other.mk"):
            with self.subTest(make_env=line):
                env_file.write_text(f"AUTOCONFIG_FILE = configs/cvm0146.config\n{line}\n")
                self.make("prj", success=False)
                self.assertEqual(baseline, digest_tree(build))
        env_file.write_text("# comment" + "\\" + "\nAUTOCONFIG_FILE = configs/cvm0146.config\n")
        self.make("prj", success=False)
        self.assertEqual(baseline, digest_tree(build))
        self.configure()
        config.write_text(EVB.replace("CONFIG_TASK_CVM0146_EVB=y",
                                      "# comment" + "\\" + "\nCONFIG_TASK_CVM0146_EVB=y"),
                          encoding="utf-8")
        self.make("prj", success=False)
        self.assertEqual(baseline, digest_tree(build))
        self.configure()
        # The user can select a valid new preset even from a bad stale make.env.
        self.assertNotIn("CONFIG_TASK_BCM", env_file.read_text())

    def test_rst_actual_tk_saved_presets(self):
        # Compile the actual parser, stub display widgets only, and use the
        # generated writer plus header/tail scripts (not fabricated config headers).
        scripts = self.work / "scripts/tkconfig"
        parser = self.work / "rst-tkparse.exe"
        check_run(self, ["gcc", *(scripts / f for f in ("tkparse.c", "tkcond.c", "tkgen.c")),
                         "-o", parser], self.work)
        main = check_run(self, [parser, "src/Kconfig"], self.work)
        header_tk = (scripts / "header.tk").read_text(encoding="utf8")
        tail_tk = (scripts / "tail.tk").read_text(encoding="utf8").split("button .f0.right.save", 1)[0]
        stub = (
            "set argc 0\nset argv {}\n"
            "proc button {args} {return [lindex $args 0]}\n"
            "proc frame {args} {return [lindex $args 0]}\n"
            "proc bind {args} {}\nproc pack {args} {}\nproc wm {args} {}\n"
            "rename unknown tcl_unknown_original\n"
            "proc unknown {cmd args} {"
            "if {[string index $cmd 0] eq \".\"} {return {0 1 2 3 white}};"
            "return [uplevel 1 [list tcl_unknown_original $cmd {*}$args]]}\n"
        )
        prior_path = os.environ["PATH"]
        prior_cwd = os.getcwd()
        try:
            os.environ["PATH"] = self.native_env["PATH"]
            for preset in PRESETS:
                with self.subTest(preset=preset):
                    self.tool("prj.py", "cfg", preset)
                    tcl = tkinter.Tcl()
                    tcl.eval(stub)
                    tcl.call("cd", self.work.as_posix())
                    tcl.eval(header_tk)
                    tcl.eval(main)
                    tcl.eval(tail_tk)
                    tcl.eval("writeconfig .config autoconfig.h")
                    config = (self.work / ".config").read_text(encoding="utf8")
                    header = (self.work / "autoconfig.h").read_text(encoding="utf8")
                    enabled = preset == PRESETS[-1]
                    self.assertEqual("CONFIG_DRIVER_RST=y" in config.splitlines(), enabled)
                    self.assertEqual("#define CONFIG_DRIVER_RST 1" in header.splitlines(), enabled)
                    for key, value in (("CONFIG_HSE_VALUE", "16000000"),
                                       ("CONFIG_LSE_VALUE", "32768"), ("CONFIG_CORE_MHZ", "120")):
                        self.assertIn(f"{key}={value}", config.splitlines())
                        self.assertIn(f"#define {key} ({value})", header.splitlines())
                    for key in ("CONFIG_WITH_HSE", "CONFIG_WITH_LSE"):
                        self.assertNotIn(f"{key}=y", config.splitlines())
                        self.assertFalse(any(line.startswith(f"#define {key} ") for line in header.splitlines()))
                    self.tool("prj.py", "check", ".config")
                    self.make("prj")
                    target = self.work / "build/project.uvprojx"
                    tree = ET.parse(target)
                    for language in ("Cads", "Aads"):
                        defines = tree.findtext(f".//{language}/VariousControls/Define").split(",")
                        for macro in ("HSE_VALUE=16000000", "LSE_VALUE=32768", "CORE_MHZ=120"):
                            self.assertEqual(defines.count(macro), 1)
                        self.assertFalse(any("_USE_EXT_OSC_" in macro for macro in defines))
                    for item in tree.findall(".//FilePath"):
                        source = target.parent / item.text.replace("\\", "/")
                        self.assertTrue(source.is_file(), f"{preset}: missing {source}")
                    files = [p.text.replace("\\", "/").lower()
                             for p in tree.findall(".//FilePath")]
                    self.assertFalse(any(p.endswith("/system_m014x.c") for p in files))
                    self.assertEqual(any(p.endswith("/rst/rst_cvm0146.c") for p in files), enabled)
        finally:
            os.chdir(prior_cwd)
            os.environ["PATH"] = prior_path

    def test_native_project_and_recursive_export(self):
        self.configure()
        self.make("prj")
        project = self.work / "build/project.uvprojx"
        targets = ET.parse(project).findall(".//Target")
        self.assertEqual(len(targets), 1)
        self.assertEqual(targets[0].findtext(".//Device"), "CVM0146")
        self.assertEqual(targets[0].findtext(".//uAC6"), "1")
        files = [p.text.replace("\\", "/").lower() for p in targets[0].findall(".//FilePath")]
        self.assertTrue(any("/cpu/cvm0146/" in p for p in files))
        self.assertFalse(any("/cpu/stm8l/" in p or "/cpu/stm32" in p for p in files))
        # Git metadata for version stamping remains inside this disposable fixture.
        check_run(self, ("git", "init", "-q"), self.work)
        check_run(self, ("git", "-c", "user.name=UFM Host fixture",
                         "-c", "user.email=ufm-host@example.invalid", "commit",
                         "--allow-empty", "-qm", "isolated fixture"), self.work)
        self.make("export")
        exported = self.work / "export-src"
        self.assertTrue((exported / "build/project.uvprojx").is_file())
        self.assertTrue((exported / "version.h").is_file())
        self.assertEqual((exported / "build/ulp/config.h").read_bytes(),
                         (self.work / "autoconfig.h").read_bytes())

    def test_refresh_rejects_before_writing_product(self):
        fixture = self.work / "refresh-input"
        fixture.mkdir(exist_ok=True)
        (fixture / "ulp").mkdir(exist_ok=True)
        for product, preset in (("turn_lamp", PRESETS[1]), ("evb_body_demo", PRESETS[2])):
            self.configure(preset)
            header = fixture / "ulp/config.h"
            original_header = (self.work / "autoconfig.h").read_text()
            self.make("prj")
            original_tree = ET.parse(self.work / "build/project.uvprojx")
            project = fixture / "project.uvprojx"
            output = self.work / "project" / product
            result = output / (product + ".uvprojx")
            generated_header = output / "generated/ulp/config.h"
            files = (result, generated_header)
            original = [p.read_bytes() for p in files]
            command = [sys.executable, "-B", output / "refresh_keil.py", fixture]
            task = "CONFIG_TASK_TURN_LAMP" if product == "turn_lamp" else "CONFIG_TASK_EVB_BODY_DEMO"
            for key, bad in [
                (key, original_header.replace(f"#define {key} 1", f"#define {key} 0"))
                for key in ("CONFIG_CPU_CVM0146", "CONFIG_CORE_CM4", "CONFIG_UV5", task)
            ] + [
                (key, original_header + f"\n#define {key} 1\n")
                for key in ("CONFIG_CPU_STM8L", "CONFIG_CORE_CM3", "CONFIG_IAR", "CONFIG_TASK_TEST", task)
            ]:
                with self.subTest(product=product, header=key):
                    original_tree.write(project, encoding="utf-8", xml_declaration=True)
                    header.write_text(bad, encoding="utf-8")
                    check_run(self, command, self.work, success=False)
                    self.assertEqual(original, [p.read_bytes() for p in files])
            for path, value in ((".//Device", "STM8L"), (".//Cpu", "Cortex-M3"),
                                (".//uAC6", "0"), (".//pCCUsed", "5060750::V5.06::ARMCC")):
                with self.subTest(product=product, xml=path):
                    header.write_text(original_header, encoding="utf-8")
                    tree = deepcopy(original_tree)
                    tree.find(path).text = value
                    tree.write(project, encoding="utf-8", xml_declaration=True)
                    check_run(self, command, self.work, success=False)
                    self.assertEqual(original, [p.read_bytes() for p in files])
            tree = deepcopy(original_tree)
            tree.find(".//Targets").append(deepcopy(tree.find(".//Target")))
            tree.write(project, encoding="utf-8", xml_declaration=True)
            check_run(self, command, self.work, success=False)
            self.assertEqual(original, [p.read_bytes() for p in files])
            for language in ("Cads", "Aads"):
                for field, value in (("Define", "_USE_EXT_OSC_"),
                                     ("Define", "_USE_EXT_OSC_=0"),
                                     ("Define", "_USE_EXT_OSC_()=0"),
                                     ("Define", "CORE_MHZ=60"),
                                     ("Define", "CORE_MHZ=120"),
                                     ("Undefine", "CORE_MHZ"),
                                     ("MiscControls", "-D_USE_EXT_OSC_=0"),
                                     ("MiscControls", '-D "_USE_EXT_OSC_()=0"'),
                                     ("MiscControls", '-D "_USE_EXT_OSC_=0"'),
                                     ("MiscControls", '-U "CORE_MHZ"'),
                                     ("MiscControls", "-UCORE_MHZ")):
                    with self.subTest(product=product, language=language, field=field, value=value):
                        tree = deepcopy(original_tree)
                        node = tree.find(f".//{language}/VariousControls/{field}")
                        if field == "Define":
                            node.text = node.text + "," + value
                        else:
                            node.text = value
                        tree.write(project, encoding="utf-8", xml_declaration=True)
                        header.write_text(original_header, encoding="utf-8")
                        check_run(self, command, self.work, success=False)
                        self.assertEqual(original, [p.read_bytes() for p in files])
                for field in ("Define", "Undefine", "MiscControls", "VariousControls"):
                    tree = deepcopy(original_tree)
                    scope = tree.find(f".//{language}")
                    control = scope.find("VariousControls")
                    if field == "VariousControls":
                        duplicate = ET.SubElement(scope, field)
                        ET.SubElement(duplicate, "Define").text = "_USE_EXT_OSC_=0"
                    else:
                        ET.SubElement(control, field).text = "_USE_EXT_OSC_=0"
                    tree.write(project, encoding="utf-8", xml_declaration=True)
                    check_run(self, command, self.work, success=False)
                    self.assertEqual(original, [p.read_bytes() for p in files])
                # File-level compiler options must not override the target.
                tree = deepcopy(original_tree)
                file_node = tree.find(".//File")
                option = ET.SubElement(file_node, "FileOption")
                arm = ET.SubElement(option, "FileArmAds")
                scope = ET.SubElement(arm, language)
                control = ET.SubElement(scope, "VariousControls")
                ET.SubElement(control, "Define").text = "_USE_EXT_OSC_=0"
                tree.write(project, encoding="utf-8", xml_declaration=True)
                check_run(self, command, self.work, success=False)
                self.assertEqual(original, [p.read_bytes() for p in files])
                for macro in ("HSE_VALUE=16000000", "LSE_VALUE=32768", "CORE_MHZ=120",
                              "STACK_SIZE=0x800", "HEAP_SIZE=0x1000"):
                    tree = deepcopy(original_tree)
                    node = tree.find(f".//{language}/VariousControls/Define")
                    if macro in node.text.split(","):
                        node.text = ",".join(item for item in node.text.split(",") if item != macro)
                        tree.write(project, encoding="utf-8", xml_declaration=True)
                        check_run(self, command, self.work, success=False)
                        self.assertEqual(original, [p.read_bytes() for p in files])
            # Positive refresh uses the actual native generated XML, not an empty template.
            header.write_text(original_header, encoding="utf-8")
            original_tree.write(project, encoding="utf-8", xml_declaration=True)
            check_run(self, command, self.work)
            self.assertEqual(header.read_bytes(), generated_header.read_bytes())
            self.assertEqual(ET.parse(result).findtext(".//Device"), "CVM0146")

    def test_xconfig_explicit_save_and_cancel(self):
        self.configure()
        preset = self.work / "configs/cvm0146.config"
        original = preset.read_bytes()
        build = self.work / "build"
        build.mkdir(exist_ok=True)
        baseline = digest_tree(build)
        # Imported parser caches may be ELF or PE depending on the last host.
        # Clean and rebuild only this disposable native parser from its C sources.
        self.make("xconfig_clean")
        self.assertEqual(digest_tree(build), baseline)
        wish = self.work / "fake-wish.sh"
        # A non-interactive Bash function is resolved before any native Wish
        # executable (Git Bash may reconstruct PATH on Windows). First verify
        # the seam, so a real GUI cannot be opened by this Host fixture.
        wish.write_text(
            "wish() {\n"
            "test \"$1\" = -f || exit 2\n"
            "test \"$2\" = .lconfig-launch.tk || exit 2\n"
            "grep -Fx 'source -encoding utf-8 lconfig.tk' \"$2\" || exit 2\n"
            "if [ \"$UFM_TEST_WISH\" = save ]; then\n"
            "  cp fake-config .config || exit 1\n"
            "  cp fake-header autoconfig.h || exit 1\n"
            "  touch .config.saved\n"
            "fi\n"
            "}\n",
            encoding="ascii", newline="\n")
        env = dict(self.native_env, BASH_ENV=wish.as_posix())
        evidence = check_run(self, [self.shell, "-c",
                                    "test ! -r /usr/bin/wish84.exe && type wish"],
                             self.work, env=env)
        self.assertIn("wish is a function", evidence)
        self.tool("tkconfig/cfgc.py", ".config", "autoconfig.h")
        # Existing generated header and stale marker must not turn Cancel into Save.
        config = self.work / ".config"
        config.write_text(EVB.replace('CONFIG_BOARD_NAME="CVM0146"',
                                      'CONFIG_BOARD_NAME="CVM0146 GUI fixture"'), encoding="utf-8")
        self.tool("tkconfig/cfgc.py", ".config", "autoconfig.h")
        marker = self.work / ".config.saved"
        marker.touch()
        output = self.make("xconfig", env=dict(env, UFM_TEST_WISH="cancel"))
        self.assertFalse(marker.exists())
        self.assertFalse((self.work / ".lconfig-launch.tk").exists())
        self.assertEqual(preset.read_bytes(), original)
        self.assertEqual(digest_tree(build), baseline)
        self.assertNotIn("cfg_stack", output)
        # Exercise native parser output and actual Tcl config read/write, not
        # only the fake wish payload. Stub presentation; no Tk window opens.
        previous_path = os.environ["PATH"]
        os.environ["PATH"] = self.native_env["PATH"]
        self.addCleanup(os.environ.__setitem__, "PATH", previous_path)
        tcl = tkinter.Tcl()
        tcl.eval("""
            set argc 0
            set argv {}
            proc button {args} {return [lindex $args 0]}
            proc frame {args} {return [lindex $args 0]}
            proc bind {args} {}
            proc pack {args} {}
            proc wm {args} {}
            rename unknown tcl_unknown_original
            proc unknown {cmd args} {
                if {[string index $cmd 0] eq "."} {return {0 1 2 3 white}}
                return [uplevel 1 [list tcl_unknown_original $cmd {*}$args]]
            }
        """)
        previous_cwd = os.getcwd()
        self.addCleanup(os.chdir, previous_cwd)
        tcl.call("cd", self.work.as_posix())
        # Test actual default loading without a working configuration.
        config.unlink()
        tkscripts = self.work / "scripts/tkconfig"
        tcl.eval((tkscripts / "header.tk").read_text(encoding="utf-8"))
        tcl.eval((self.work / "main.tk").read_text(encoding="utf-8"))
        tcl.eval((tkscripts / "tail.tk").read_text(encoding="utf-8")
                 .split("button .f0.right.save", 1)[0])
        tcl.call("writeconfig", ".config", "autoconfig.h")
        first = config.read_bytes()
        # The duplicate tracker must reset on another Save in this interpreter.
        tcl.setvar("CONFIG_BOARD_NAME", "CVM0146 Tcl fixture")
        tcl.call("writeconfig", ".config", "autoconfig.h")
        self.assertNotEqual(config.read_bytes(), first)
        self.assertIn(b'CONFIG_BOARD_NAME="CVM0146 Tcl fixture"', config.read_bytes())
        for key, value in (("CONFIG_CPU_CVM0146", 1), ("CONFIG_DRIVER_UART2", 0)):
            m = tcl.call("open", "duplicate-test.config", "w")
            h = tcl.call("open", "duplicate-test.h", "w")
            with self.assertRaisesRegex(tkinter.TclError, key):
                tcl.call("write_tristate", m, h, key, value, "1", 1)
            self.assertFalse(marker.exists())
            self.assertFalse((self.work / ".lconfig-launch.tk").exists())
        # A previously successful Save marker must not survive a later
        # failed generation in the real writeconfig procedure.
        marker.touch()
        tcl.eval("""
            rename write_tristate write_tristate_real
            proc write_tristate {f1 f2 name value deps modset} {
                write_tristate_real $f1 $f2 $name $value $deps $modset
                if {$name eq "CONFIG_CPU_CVM0146"} {
                    write_tristate_real $f1 $f2 $name $value $deps $modset
                }
            }
        """)
        try:
            with self.assertRaisesRegex(tkinter.TclError, "CONFIG_CPU_CVM0146"):
                tcl.call("writeconfig", "conflict.config", "conflict.h")
            self.assertFalse(marker.exists())
            self.assertFalse((self.work / ".lconfig-launch.tk").exists())
        finally:
            tcl.eval("rename write_tristate {}; rename write_tristate_real write_tristate")
        os.chdir(previous_cwd)
        os.environ["PATH"] = previous_path
        tk_config = config.read_bytes().decode("utf-8")
        tk_header = (self.work / "autoconfig.h").read_bytes().decode("utf-8")
        self.assertTrue(any(ord(c) > 127 for c in tk_config))
        self.assertTrue(any(ord(c) > 127 for c in tk_header))
        self.assertEqual(tk_config.count("CONFIG_DRIVER_UART2=y"), 1)
        self.assertEqual(tk_header.count("#define CONFIG_DRIVER_UART2 1"), 1)
        self.tool("prj.py", "check", ".config")
        self.assertEqual(preset.read_bytes(), original)
        self.assertEqual(digest_tree(build), baseline)
        # Save/Cancel checks use the actual generated pair from above.
        valid = config.read_bytes()
        valid_header = (self.work / "autoconfig.h").read_bytes()
        (self.work / "fake-config").write_bytes(
            valid + b"\nCONFIG_CPU_STM8L=y\n")
        (self.work / "fake-header").write_bytes(valid_header)
        output = self.make("xconfig", success=False, env=dict(env, UFM_TEST_WISH="save"))
        self.assertIn("CONFIG_CPU_STM8L", output)
        self.assertNotIn("cfg_stack", output)
        self.assertEqual(preset.read_bytes(), original)
        self.assertFalse(marker.exists())
        self.assertFalse((self.work / ".lconfig-launch.tk").exists())
        self.assertEqual(digest_tree(build), baseline)
        (self.work / "fake-config").write_bytes(valid)
        (self.work / "fake-header").write_bytes(valid_header)
        # Inject a failing cfg_stack prerequisite in the isolated copy only.
        # The valid GUI pair must not be copied before this failure.
        makefile = self.work / "Makefile"
        original_makefile = makefile.read_bytes()
        with makefile.open("ab") as test_makefile:
            test_makefile.write(b"\ncfg_stack: fail_fixture_stack\n"
                                b"fail_fixture_stack:\n\t@exit 3\n")
        try:
            self.make("xconfig", success=False, env=dict(env, UFM_TEST_WISH="save"))
            self.assertEqual(preset.read_bytes(), original)
            self.assertEqual(digest_tree(build), baseline)
        finally:
            makefile.write_bytes(original_makefile)
        self.make("xconfig", env=dict(env, UFM_TEST_WISH="save"))
        self.assertEqual(preset.read_bytes(), valid)
        self.assertFalse(marker.exists())
        self.assertFalse((self.work / ".lconfig-launch.tk").exists())
        self.assertEqual(digest_tree(build), baseline)

        # With no selection, explicit Save may update the working pair only.
        # Missing or archived preset paths must never be created/overwritten.
        env_file = self.work / "make.env"
        env_file.unlink()
        self.make("xconfig", env=dict(env, UFM_TEST_WISH="save"))
        self.assertEqual(preset.read_bytes(), valid)
        legacy = self.work / "configs/old_defconfig.config"
        shutil.copyfile(OLD_DEFAULT, legacy)
        previous = legacy.read_bytes()
        for dest in (legacy.relative_to(self.work).as_posix(), "configs/no-such.config"):
            with self.subTest(dest=dest):
                env_file.write_text(f"AUTOCONFIG_FILE = {dest}\n")
                self.make("xconfig", success=False, env=dict(env, UFM_TEST_WISH="save"))
                self.assertEqual(legacy.read_bytes(), previous)
                self.assertFalse((self.work / "configs/no-such.config").exists())
                self.assertEqual(digest_tree(build), baseline)
        # Restore the isolated preset for any subsequent methods.
        preset.write_bytes(original)
