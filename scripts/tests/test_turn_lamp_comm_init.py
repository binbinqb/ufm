"""Exercise product initialization with the real generated bindings and middleware."""
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SRC = ROOT / "src"
PRODUCT = ROOT / "project/turn_lamp"


def build(folder, comm_source=PRODUCT / "comm.c"):
    include = folder / "ulp"
    include.mkdir()
    (include / "sys.h").write_text(
        "#pragma once\n#include <stdint.h>\n#include <stddef.h>\n"
        "#define CONFIG_CPU_CVM0146 1\n"
        "#define CONFIG_CANIF_RX_QUEUE_SIZE 4\n"
        "#define CONFIG_CANIF_TX_QUEUE_SIZE 4\n"
        "uint32_t time_now_ms(void);\n", encoding="ascii")
    canif = SRC / "mid/canif"
    dbc = SRC / "mid/dbc"
    generated = PRODUCT / "generated"
    exe = folder / "turn_lamp_comm.exe"
    args = ["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic"]
    for path in (folder, SRC / "include", canif, dbc, PRODUCT, generated, generated / "rte"):
        args += ["-I", str(path)]
    sources = [HERE / "turn_lamp_comm_init.c", comm_source,
               *(canif / name for name in ("canif.c", "can_buf_rx.c", "can_buf_tx.c")),
               *(dbc / name for name in ("dbc_comm.c", "dbc_rx.c", "dbc_tx.c")),
               *sorted(generated.rglob("*.c"))]
    subprocess.run(args + [str(path) for path in sources] + ["-o", str(exe)],
                   check=True, timeout=60)
    return exe


class TestTurnLampCommInit(unittest.TestCase):
    def test_init_and_retry(self):
        with tempfile.TemporaryDirectory() as temp:
            exe = build(Path(temp))
            for case in ("normal", "bad-config", "irq-failure"):
                with self.subTest(case=case):
                    run = subprocess.run([str(exe), case], capture_output=True,
                                         text=True, timeout=5)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
