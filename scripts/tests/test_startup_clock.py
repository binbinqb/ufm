"""Check the CVM0146 reset-time clock sequence for both SDK clock profiles."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
CPU = HERE.parents[1] / "src/cpu/cvm0146"
SDK = CPU / "sdk"

def compile_profile(root, external, baseline=False):
    include = root / "drivers/cpu"
    include.mkdir(parents=True, exist_ok=True)
    (include / "cpu_drv.h").write_text('#include "startup_clock_host.h"\n')
    # The vendor file uses ../cpu_drv.h; copy unchanged so the old behavior
    # can be replayed with exactly the same simulated hardware.
    if baseline:
        unit = include / "startup/system_M014x.c"
        unit.parent.mkdir(exist_ok=True)
        shutil.copyfile(SDK / "drivers/cpu/startup/system_M014x.c", unit)
    else:
        unit = CPU / "system_cvm0146.c"
    exe = root / ("external.exe" if external else "internal.exe")
    flags = ["gcc", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
             "-I", root, "-I", HERE, "-I", SDK / "reg", "-I", SDK / "drivers/cpu/startup",
             "-I", SDK, '-DCLOCK_IMPLEMENTATION="' + unit.as_posix() + '"']
    if baseline:
        flags.append("-DVENDOR_BASELINE")
    if external:
        flags.append("-D_USE_EXT_OSC_")
    subprocess.run([*flags, HERE / "startup_clock.c", "-o", exe], check=True)
    return exe

@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TestStartupClock(unittest.TestCase):
    def check_profile(self, external):
        cases = ["cold", "handoff", "pending-source", "no-firc", "firc", "lock", "select", "lost-lock"]
        if external:
            cases += ["crystal", "delay"]
        else:
            cases += ["last-read", "too-late"]
        with tempfile.TemporaryDirectory() as tmp:
            exe = compile_profile(Path(tmp), external)
            for case in cases:
                with self.subTest(case=case):
                    subprocess.run([exe, case], check=True, timeout=5)

    def test_internal_reference(self):
        self.check_profile(False)

    def test_external_crystal(self):
        self.check_profile(True)
