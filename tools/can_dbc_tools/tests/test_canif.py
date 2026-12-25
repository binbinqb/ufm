"""Compile the real CanIf and CAN API with two simulated controllers."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[2] / "src"


@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class CanIfTest(unittest.TestCase):
    def test_driver_mailbox_selection(self):
        # 只替换访问寄存器的函数，四个实例都使用各自文件里的选槽和参数检查。
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "ulp").mkdir()
            (root / "ulp/sys.h").write_text("#include <stddef.h>\n#define CONFIG_CPU_CVM0146 1\n")
            for channel in range(4):
                with self.subTest(channel=channel):
                    config_exe = root / f"config{channel}.exe"
                    exe = root / f"mailbox{channel}.exe"
                    path = SRC / "drivers/can" / f"can{channel}_cvm0146.c"
                    driver = path.read_text(encoding="utf-8")
                    start = driver.index("static int can_send_slot(")
                    end = driver.index("static int can_recv(", start)
                    (root / "send.inc").write_text(driver[start:end], encoding="utf-8")
                    init = driver[driver.index("static void can_init("):driver.index("static int can_send_mb(")]
                    filters = driver[driver.index("static void can_mark_unavailable("):
                                     driver.index("static uint16_t can_err_events(")]
                    (root / "config.inc").write_text(init + filters, encoding="utf-8")
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                        "-I", root, "-I", SRC / "include",
                        HERE / "can_config.c", "-o", config_exe
                    ], check=True)
                    subprocess.run([config_exe], check=True, timeout=5)
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                        "-I", root, "-I", SRC / "include",
                        HERE / "can_mailbox.c", "-o", exe
                    ], check=True)
                    subprocess.run([exe], check=True, timeout=5)

    def test_rx_buffer_boundaries(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "ulp").mkdir()
            (root / "ulp/sys.h").write_text(
                "#pragma once\n#include <stddef.h>\n#define CONFIG_CPU_CVM0146 1\n"
            )
            for capacity in (1, 4, 32):
                with self.subTest(capacity=capacity):
                    exe = root / f"rx{capacity}.exe"
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                        f"-DCONFIG_CANIF_RX_QUEUE_SIZE={capacity}",
                        "-I", root, "-I", SRC / "include", "-I", SRC / "mid/canif",
                        SRC / "mid/canif/can_buf_rx.c", HERE / "can_buf_rx.c", "-o", exe,
                    ], check=True)
                    subprocess.run([exe], check=True, timeout=5)

    def test_tx_buffer_boundaries(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "ulp").mkdir()
            for capacity in (1, 4, 16):
                with self.subTest(capacity=capacity):
                    (root / "ulp/sys.h").write_text(
                        "#pragma once\n#include <stddef.h>\n"
                        "#define CONFIG_CPU_CVM0146 1\n"
                        f"#define CONFIG_CANIF_TX_QUEUE_SIZE {capacity}\n",
                        encoding="ascii",
                    )
                    exe = root / f"tx{capacity}.exe"
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                        "-I", root, "-I", SRC / "include", "-I", SRC / "mid/canif",
                        SRC / "mid/canif/can_buf_tx.c", HERE / "can_buf_tx_check.c", "-o", exe,
                    ], check=True)
                    subprocess.run([exe], check=True, timeout=5)

    def test_sparse_channels_and_faults(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "ulp").mkdir()
            (root / "ulp/sys.h").write_text("""
#pragma once
#include <stddef.h>
#include <stdint.h>
#define CONFIG_CPU_CVM0146 1
#define CONFIG_LIB_SHELL 1
#define CONFIG_CAN_CMD 1
#define CONFIG_CANIF_RX_QUEUE_SIZE 2
#define CONFIG_CANIF_TX_QUEUE_SIZE 5
uint32_t time_now_ms(void);
""")
            exe = root / "canif.exe"
            subprocess.run([
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", root, "-I", SRC / "include", "-I", SRC / "mid/canif",
                SRC / "mid/canif/canif.c", SRC / "mid/canif/can_buf_rx.c",
                SRC / "mid/canif/can_buf_tx.c", HERE / "canif_faults.c", "-o", exe
            ], check=True)
            subprocess.run([exe], check=True, timeout=5)

    def test_managed_channel_contract(self):
        cases = (
            "cold-bind", "mixed-healthy", "mixed-clean-rollback", "mixed-rollback",
            "attach-detach", "gates-fences", "open-qualification", "status-faults",
        )
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "ulp").mkdir()
            (root / "ulp/sys.h").write_text(
                "#pragma once\n#include <stddef.h>\n#include <stdint.h>\n"
                "#define CONFIG_CPU_CVM0146 1\n#define CONFIG_CAN_MANAGED 1\n"
                "#define CONFIG_CANIF_TX_QUEUE_SIZE 5\n"
                "uint32_t time_now_ms(void);\n",
                encoding="ascii",
            )
            canif = SRC / "mid/canif"
            for short_enums in (False, True):
                compiler = ["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic"]
                if short_enums:
                    compiler.append("-fshort-enums")
                options = ["-I", root, "-I", SRC / "include", "-I", canif]
                sources = [canif / name for name in ("canif.c", "can_buf_rx.c", "can_buf_tx.c")]
                for capacity in (1, 2, 8):
                    with self.subTest(short_enums=short_enums, capacity=capacity):
                        exe = root / f"managed_{short_enums}_{capacity}.exe"
                        subprocess.run([
                            *compiler, *options, *sources, HERE / "canif_managed.c",
                            f"-DCONFIG_CANIF_RX_QUEUE_SIZE={capacity}", "-o", exe,
                        ], check=True)
                        for case in cases:
                            with self.subTest(case=case):
                                subprocess.run([exe, case], check=True, timeout=5)

                # The original entry point must behave as before in an opt-in binary.
                with self.subTest(short_enums=short_enums, entry="legacy"):
                    legacy = root / f"legacy_{short_enums}.exe"
                    subprocess.run([
                        *compiler, *options, *sources, HERE / "canif_faults.c",
                        "-DCONFIG_CANIF_RX_QUEUE_SIZE=2", "-DCONFIG_LIB_SHELL=1",
                        "-DCONFIG_CAN_CMD=1", "-o", legacy,
                    ], check=True)
                    subprocess.run([legacy], check=True, timeout=5)
