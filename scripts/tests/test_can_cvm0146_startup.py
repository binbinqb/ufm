"""Run CVM0146 CAN readiness checks against the four production drivers and shell."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[1] / "src"
SDK = SRC / "cpu/cvm0146/sdk"
CASES = ("controller", "rx-overrun", "cold-rx", "cold-err", "cold-clear", "cold-remove", "regs", "flush", "ready",
         "failed-reinit", "shell-fail", "shell-ready", "shell-busoff", "shell-owned",
         "own-cold-flush", "own-shell-recv", "own-shell-filt", "own-rx-poll",
         "own-rx-flush", "own-tx-idle", "own-tx-code9", "own-tx-code4",
         "own-tx-code15", "own-tx-abort-idle", "own-format", "own-format-invalid",
         "own-format-console")


def build(directory, debug, busoff=False, baseline=None):
    # C1A_DRIVER_DIR may name a frozen pre-fix directory to reproduce the red run.
    drivers = Path(os.environ.get("C1A_DRIVER_DIR", SRC / "drivers/can"))
    for name in ("ulp", "shell"):
        (directory / name).mkdir(exist_ok=True)
    shutil.copyfile(HERE / "can_cvm0146_host.h", directory / "ulp/sys.h")
    (directory / "shell/shell.h").write_text(
        "#pragma once\ntypedef struct shell_s shell_t;\n", encoding="ascii")
    tree = SRC
    if baseline is not None:
        tree = baseline / "src"
        drivers = tree / "drivers/can"
    exe = directory / "can_startup.exe"
    includes = [directory, tree / "include", tree / "mid/canif", SRC / "include", SDK / "reg",
                SDK / "drivers/flexcan"]
    cmd = ["gcc", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
           "-Wno-pointer-to-int-cast", "-Wno-unused-parameter",
           f"-DCONFIG_DEBUG={debug}"]
    if busoff:
        cmd.append("-DHOST_IRQ_MODEL")
    if not busoff:
        cmd.append("-DHOST_STARTUP_ALLOC")
    if baseline is not None:
        cmd.append("-DHOST_BASELINE")
    for path in includes:
        cmd.extend(["-I", path])
    sources = [drivers / f"can{i}_cvm0146.c" for i in range(4)]
    # The unmodified legacy shell has a signed loop index in its unrelated filter command.
    shell_obj = directory / "can_cmd.o"
    shell_src = drivers / "can_cmd.c"
    if baseline is not None:
        shell_src = SRC / "drivers/can/can_cmd.c"
    subprocess.run(cmd + ["-Wno-sign-compare", "-c", shell_src, "-o", shell_obj], check=True)
    fixture = HERE / "can_cvm0146_startup.c"
    if busoff:
        fixture = HERE / "can_cvm0146_busoff.c"
        for name in ("canif.c", "can_buf_rx.c", "can_buf_tx.c"):
            sources.append(tree / "mid/canif" / name)
    subprocess.run(cmd + sources + [shell_obj, fixture, "-o", exe], check=True)
    return exe


class TestCanStartup(unittest.TestCase):
    def test_driver_and_shell(self):
        for debug in (0, 1):
            with tempfile.TemporaryDirectory() as temp:
                exe = build(Path(temp), debug)
                for port in range(4):
                    for case in CASES:
                        with self.subTest(debug=debug, port=port, case=case):
                            run = subprocess.run([exe, str(port), case], capture_output=True,
                                                 text=True, timeout=3)
                            self.assertEqual(run.returncode, 0, run.stderr)
                            if case.startswith("shell-"):
                                replies = run.stdout.strip().splitlines()
                                self.assertEqual(replies[0], f"<+0, CAN{port}")
                                expected = {"shell-fail": "<-300,", "shell-owned": "<-200,"}
                                self.assertTrue(replies[-1].startswith(expected.get(case, "<+0,")),
                                                replies)
                            if case == "regs":
                                self.assertIn(f"CAN{port} MCR=", run.stdout)
                                self.assertIn("FRZACK=1", run.stdout)
                                self.assertIn("CTRL1=00001555", run.stdout)


BUSOFF_CASES = ("normal", "persistent", "between-samples", "after-status",
                "poll-then-isr", "isr-then-poll", "shell", "clear-before-poll",
                "clear-subscribed", "late-clear", "late-isr", "reinit", "wrap", "batch",
                "detail-poll", "detail-shell", "detail-batch", "detail-clear", "detail-rebind")


class TestBusOff(unittest.TestCase):
    def test_driver_and_canif(self):
        for debug in (0, 1):
            with tempfile.TemporaryDirectory() as temp:
                exe = build(Path(temp), debug, busoff=True)
                for port in range(4):
                    for case in BUSOFF_CASES:
                        with self.subTest(debug=debug, port=port, case=case):
                            run = subprocess.run([exe, str(port), case], capture_output=True,
                                                 text=True, timeout=3)
                            self.assertEqual(run.returncode, 0, run.stderr)
                            if case in ("shell", "detail-shell"):
                                self.assertEqual(run.stdout.count("state=0"), 2, run.stdout)


if __name__ == "__main__":
    unittest.main()
