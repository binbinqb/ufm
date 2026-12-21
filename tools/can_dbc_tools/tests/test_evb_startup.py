"""Build the EVB foreground loop with simulated CAN, clock and board IO."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
SRC = HERE.parents[2] / "src"
DBC = SRC / "mid/dbc"
TASKS = SRC / "tasks/cvm0146_evb"
GEN = TASKS / "generated"


@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TestEvbStartup(unittest.TestCase):
    def test_startup_without_console(self):
        with tempfile.TemporaryDirectory() as tmp:
            headers = Path(tmp) / "ulp"
            headers.mkdir()
            (headers / "led.h").touch()
            (headers / "sys.h").write_text("""
#pragma once
#include <stddef.h>
#include <stdint.h>
#define CONFIG_CPU_CVM0146 1
#define CONFIG_CANIF 1
#define CONFIG_DBC 1
#define CONFIG_UDS 1
#define CONFIG_ISOTP 1
#define CONFIG_EVB_RTE 1
#define CONFIG_DRIVER_CAN0 1
#define CONFIG_DRIVER_CAN1 1
#define CONFIG_CANIF_RX_QUEUE_SIZE 2
#define CONFIG_CANIF_TX_QUEUE_SIZE 16
#define sys_error(...)
void sys_init(void);
void sys_update(void);
void sys_feed(void);
uint32_t time_get(int offset);
""", encoding="ascii")
            (Path(tmp) / "version.h").write_text('#define CONFIG_VERSION "test-version"\n')
            uds = SRC / "mid/uds"
            isotp = SRC / "mid/isotp"
            # 用真实 IO 函数，替换板上的引脚与 ADC。
            board = (TASKS / "cvm0146_evb_cfg.c").read_text(encoding="utf-8")
            start = board.index("void rte_io_run(")
            end = board.index("\n}", start) + 2
            (Path(tmp) / "board_io.inc").write_text(board[start:end], encoding="utf-8")
            exe = Path(tmp) / "evb.exe"
            canif = SRC / "mid/canif"
            subprocess.run([
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                "-I", tmp, "-I", SRC / "include", "-I", TASKS, "-I", DBC, "-I", GEN, "-I", GEN / "rte",
                "-I", isotp, "-I", uds / "user", isotp / "isotp.c",
                uds / "stack/uds.c", uds / "user/uds_service10.c",
                uds / "user/uds_service22.c", uds / "user/uds_service3E.c",
                "-I", canif, HERE / "evb_startup.c", TASKS / "canif_cfg.c", TASKS / "comm.c",
                TASKS / "evb_load_requests.c", TASKS / "bcm_lamp.c",
                canif / "canif.c", DBC / "dbc_comm.c", DBC / "dbc_rx.c", DBC / "dbc_tx.c",
                *GEN.glob("dbc_*.c"), GEN / "rte_comm.c", GEN / "rte/app_signals.c",
                "-o", exe], check=True)
            for case in ("normal", "driver_failure", "dbc_failure", "irq_failure",
                         "load_timing", "blink"):
                with self.subTest(case=case):
                    subprocess.run([exe, case], check=True, timeout=5)

    def test_comm_sparse_routes(self):
        # 用另一份产品表验证通信调度，不改 EVB 固定的 CAN0、CAN1 矩阵。
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "ulp").mkdir()
            (root / "ulp/sys.h").write_text("""
#pragma once
#include <stddef.h>
#include <stdint.h>
#define CONFIG_CPU_CVM0146 1
#define CONFIG_CANIF_RX_QUEUE_SIZE 2
#define CONFIG_CANIF_TX_QUEUE_SIZE 2
#define CONFIG_DBC 1
#define sys_error(...)
uint32_t time_get(int offset);
""")
            exe = root / "sparse.exe"
            subprocess.run([
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                "-I", root, "-I", SRC / "include", "-I", TASKS, "-I", DBC,
                "-I", GEN, "-I", GEN / "rte", "-I", SRC / "mid/canif",
                HERE / "comm_sparse.c", TASKS / "comm.c", SRC / "mid/canif/canif.c",
                "-o", exe], check=True)
            subprocess.run([exe], check=True, timeout=5)
