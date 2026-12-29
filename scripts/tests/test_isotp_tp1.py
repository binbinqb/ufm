"""Compile TP1 core and real EVB communication initialization on the host."""
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SRC = ROOT / "src"
MID = SRC / "mid"
PRODUCT = SRC / "tasks/cvm0146_evb"
GENERATED = PRODUCT / "generated"
FLAGS = ["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-O0", "-g"]


def compile_and_run(folder, name, includes, sources):
    exe = folder / (name + ".exe")
    command = FLAGS[:]
    for path in includes:
        command += ["-I", str(path)]
    subprocess.run(command + [str(path) for path in sources] + ["-o", str(exe)],
                   check=True, timeout=60)
    subprocess.run([str(exe)], check=True, timeout=10)


class TestIsoTpTp1(unittest.TestCase):
    def test_core(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            compile_and_run(folder, "tp1", (MID / "isotp", MID / "uds/stack",
                                             MID / "uds/user"),
                            (HERE / "isotp_tp1.c", MID / "isotp/isotp.c",
                             MID / "uds/stack/uds.c"))

    def test_evb_init_failure_and_retry(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / "ulp").mkdir()
            (folder / "ulp/sys.h").write_text(
                "#pragma once\n#include <stdint.h>\n#include <stdbool.h>\n"
                "#include <stddef.h>\n#include <stdio.h>\n"
                "#define sys_error(...) ((void)0)\n"
                "#define CONFIG_CPU_CVM0146 1\n#define CONFIG_DRIVER_CAN0 1\n"
                "#define CONFIG_DRIVER_CAN1 1\n#define CONFIG_DBC 1\n"
                "#define CONFIG_EVB_RTE 1\n#define CONFIG_ISOTP 1\n#define CONFIG_UDS 1\n"
                "#define CONFIG_CANIF_RX_QUEUE_SIZE 32\n"
                "#define CONFIG_CANIF_TX_QUEUE_SIZE 16\n"
                "#define CONFIG_LIB_SHELL 0\n#define CONFIG_CAN_CMD 0\n"
                "uint32_t time_now_ms(void);\n", encoding="ascii")
            (folder / "version.h").write_text('#define CONFIG_VERSION "TP1-HOST"\n',
                                               encoding="ascii")

            # Inject a malformed transport configuration into a temporary copy only.
            # The product's UDS/CanIf/DBC objects and their generated bindings remain real.
            comm = (PRODUCT / "comm.c").read_text(encoding="utf-8")
            original = ".sendBufSize = sizeof(send_buf)"
            self.assertEqual(comm.count(original), 1)
            copied = folder / "comm.c"
            copied.write_text("#include <stdint.h>\nextern uint16_t test_diag_send_capacity;\n"
                              + comm.replace(original, ".sendBufSize = test_diag_send_capacity"),
                              encoding="utf-8")
            canif = MID / "canif"
            dbc = MID / "dbc"
            includes = (folder, SRC / "include", PRODUCT, GENERATED,
                        GENERATED / "rte", canif, dbc, MID / "isotp",
                        MID / "uds/stack", MID / "uds/user")
            sources = [HERE / "isotp_tp1_product.c", copied, PRODUCT / "canif_cfg.c",
                       *(canif / name for name in ("canif.c", "can_buf_rx.c", "can_buf_tx.c")),
                       *(dbc / name for name in ("dbc_comm.c", "dbc_tx.c", "dbc_rx.c")),
                       MID / "isotp/isotp.c", MID / "uds/stack/uds.c",
                       *(MID / "uds/user" / name for name in
                         ("uds_service10.c", "uds_service22.c", "uds_service3E.c")),
                       *sorted(GENERATED.rglob("*.c"))]
            compile_and_run(folder, "tp1-product", includes, sources)


if __name__ == "__main__":
    unittest.main()
