"""Exercise a second product using real generated CAN3 bindings and simulated IO."""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from can_dbc.generator import generate
from can_dbc.project import load, plan


HERE = Path(__file__).resolve().parent
SRC = HERE.parents[2] / "src"
FIXTURE = HERE / "product_b"


@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TestProductB(unittest.TestCase):
    def test_can0_diagnostics_and_can3_load(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in ("project.json", "can3.dbc", "bindings.json", "signals.json"):
                shutil.copyfile(FIXTURE / name, root / name)
            config = plan(load(root / "project.json"), root)
            self.assertEqual(config.channels, [3])
            generate(config)

            include = root / "ulp"
            include.mkdir()
            (include / "sys.h").write_text("""
#pragma once
#include <stddef.h>
#include <stdint.h>
#define CONFIG_CPU_CVM0146 1
#define CONFIG_CANIF 1
#define CONFIG_DBC 1
#define CONFIG_ISOTP 1
#define CONFIG_UDS 1
#define CONFIG_DRIVER_CAN0 1
#define CONFIG_DRIVER_CAN3 1
#define CONFIG_CANIF_RX_QUEUE_SIZE 4
#define CONFIG_CANIF_TX_QUEUE_SIZE 4
#define sys_error(...)
uint32_t time_now_ms(void);
""", encoding="ascii")
            (root / "version.h").write_text('#define CONFIG_VERSION "product-b-host"\n',
                                             encoding="ascii")
            canif = SRC / "mid/canif"
            dbc = SRC / "mid/dbc"
            isotp = SRC / "mid/isotp"
            uds = SRC / "mid/uds"
            tasks = SRC / "tasks/cvm0146_evb"
            gen = config.output
            exe = root / "product-b.exe"
            subprocess.run([
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                "-I", root, "-I", SRC / "include", "-I", tasks,
                "-I", canif, "-I", dbc, "-I", isotp, "-I", uds / "user",
                "-I", gen, "-I", gen / "rte",
                FIXTURE / "product_b.c", tasks / "comm.c", canif / "canif.c", canif / "can_buf_rx.c", canif / "can_buf_tx.c",
                dbc / "dbc_comm.c", dbc / "dbc_rx.c", dbc / "dbc_tx.c",
                isotp / "isotp.c", uds / "stack/uds.c",
                *(uds / "user" / f"uds_service{sid}.c" for sid in ("10", "22", "3E")),
                *sorted(gen.glob("dbc_*.c")), gen / "rte_comm.c",
                gen / "rte/app_signals.c", "-o", exe,
            ], check=True, timeout=30)
            subprocess.run([exe], check=True, timeout=5)
