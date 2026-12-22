"""Run the EVB reset-status mapping and actual CAN encoding without a board."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[2] / "src"
TASK = SRC / "tasks/cvm0146_evb"
GEN = TASK / "generated"


@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TestEvbResetReason(unittest.TestCase):
    def test_snapshot_to_wire_without_console(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            ulp = root / "ulp"
            ulp.mkdir()
            (ulp / "sys.h").write_text("""#pragma once
#include <stdint.h>
#include <stddef.h>
struct _RcmRegType_;
struct mock_mcu { struct {struct _RcmRegType_ *rcmReg;} resetDrv; };
extern struct mock_mcu cvm_mcu;
#define CONFIG_CPU_CVM0146 1
#define CONFIG_CANIF 1
#define CONFIG_DBC 1
#define CONFIG_EVB_RTE 1
""", encoding="ascii")
            for name in ("gpio", "adc", "spi", "i2c", "pwm"):
                (ulp / f"{name}.h").touch()

            exe = root / "reset_reason.exe"
            dbc = SRC / "mid/dbc"
            subprocess.run([
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                "-I", root, "-I", SRC / "include", "-I", TASK,
                "-I", SRC / "boards/cvm0146_evb", "-I", SRC / "cpu/cvm0146/sdk/reg",
                "-I", dbc, "-I", GEN, "-I", GEN / "rte",
                HERE / "evb_reset_reason.c", TASK / "cvm0146_evb_cfg.c",
                GEN / "rte/app_signals.c", GEN / "rte_comm.c", *GEN.glob("dbc_*.c"),
                dbc / "dbc_comm.c", dbc / "dbc_rx.c", dbc / "dbc_tx.c",
                "-o", exe], cwd=root, check=True)
            subprocess.run([exe], cwd=root, check=True, timeout=5)
