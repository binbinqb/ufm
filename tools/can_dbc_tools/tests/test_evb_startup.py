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
BOARD = SRC / "boards/cvm0146_evb"


@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class TestEvbStartup(unittest.TestCase):
    def test_non_rte_routes_without_evb_tables(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "ulp").mkdir()
            (root / "ulp/sys.h").write_text("""
#pragma once
#include <stddef.h>
#include <stdint.h>
#define CONFIG_CPU_CVM0146 1
#define CONFIG_CANIF 1
#define CONFIG_DRIVER_CAN0 1
#define CONFIG_DRIVER_CAN1 1
#define CONFIG_ISOTP 1
#define CONFIG_CANIF_RX_QUEUE_SIZE 4
#define CONFIG_CANIF_TX_QUEUE_SIZE 4
""", encoding="ascii")
            for dbc, uds in ((1, 1), (1, 0), (0, 1), (0, 0)):
                with self.subTest(dbc=dbc, uds=uds):
                    exe = root / "routes.exe"
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                        f"-DCONFIG_DBC={dbc}", f"-DCONFIG_UDS={uds}",
                        "-I", root, "-I", SRC / "include", "-I", TASKS,
                        "-I", SRC / "mid/canif", TASKS / "canif_cfg.c",
                        HERE / "evb_non_rte.c", "-o", exe], check=True)
                    subprocess.run([exe], check=True, timeout=5)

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
uint32_t time_now_ms(void);
""", encoding="ascii")
            (Path(tmp) / "version.h").write_text('#define CONFIG_VERSION "test-version"\n')
            # Host 没有 DWT 计数器和真实时钟驱动，只验证测量记录接入，不验证计时精度。
            (Path(tmp) / "profile_cvm0146.h").write_text("""
#pragma once
#include <stdint.h>
static inline uint32_t cvm_profile_init(void) { return 0; }
static inline uint32_t cvm_profile_cycles(void) { return 0; }
static inline uint32_t cvm_profile_stack(void) { return 0; }
""", encoding="ascii")
            uds = SRC / "mid/uds"
            isotp = SRC / "mid/isotp"
            for name in ("gpio.h", "adc.h", "pwm.h"):
                (headers / name).touch()
            exe = Path(tmp) / "evb.exe"
            canif = SRC / "mid/canif"
            build = [
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                "-I", tmp, "-I", SRC / "include", "-I", TASKS, "-I", BOARD,
                "-I", DBC, "-I", GEN, "-I", GEN / "rte",
                "-I", isotp, "-I", uds / "user", isotp / "isotp.c",
                uds / "stack/uds.c", uds / "user/uds_service10.c",
                uds / "user/uds_service22.c", uds / "user/uds_service3E.c",
                "-I", canif, HERE / "evb_startup.c", TASKS / "canif_cfg.c", GEN / "canif_tables.c", TASKS / "comm.c",
                TASKS / "evb_load_requests.c", TASKS / "bcm_lamp.c",
                canif / "canif.c", canif / "can_buf_rx.c", canif / "can_buf_tx.c", DBC / "dbc_comm.c", DBC / "dbc_rx.c", DBC / "dbc_tx.c",
                *GEN.glob("dbc_*.c"), GEN / "rte_comm.c", GEN / "rte/app_signals.c",
            ]
            subprocess.run([*build, "-o", exe], check=True)
            for case in ("normal", "driver_failure", "dbc_failure", "irq_failure",
                         "load_timing", "blink", "pwm_retry", "gpio_faults", "s3_selector", "foreground", "rx_handoff", "tick_wrap"):
                with self.subTest(case=case):
                    subprocess.run([exe, case], check=True, timeout=5)

            shell = Path(tmp) / "shell"
            shell.mkdir()
            (shell / "cmd.h").write_text("""
#pragma once
#include <stdio.h>
typedef const struct { char *name; int (*func)(int, char **); char *help; } cmd_t;
#define DECLARE_CMD(name) cmd_t name
#define cmd_return(...) do { printf(__VA_ARGS__); return 0; } while (0)
#define cmd_return_e_exec(...) do { printf(__VA_ARGS__); return 0; } while (0)
#define cmd_return_e_cnds(...) do { printf(__VA_ARGS__); return 0; } while (0)
""", encoding="ascii")
            exe = Path(tmp) / "evb-shell.exe"
            subprocess.run([*build, "-DCONFIG_LIB_SHELL=1", "-DCONFIG_CANIF_CMD=1",
                            TASKS / "comm_cmd.c", "-o", exe], check=True)
            result = subprocess.run([exe, "shell_commands"], check=True, timeout=5,
                                    capture_output=True, text=True)
            self.assertIn("CAN0 DBC RX=0", result.stdout)
            self.assertIn("CAN0 DBC RX=1", result.stdout)
            self.assertIn("CAN0 isotp_rx=0 session=01", result.stdout)

    def test_io_driver_options(self):
        # 单独编译 IO 文件，覆盖无 RTE、无 ADC、单 ADC 和无 PWM。
        with tempfile.TemporaryDirectory() as tmp:
            headers = Path(tmp) / "ulp"
            headers.mkdir()
            (headers / "sys.h").write_text("#include <stdint.h>\n#include <stdbool.h>\n")
            (headers / "led.h").write_text("typedef int led_t, led_status_t; enum {LED_R, LED_G, LED_B};")
            (headers / "gpio.h").write_text("""
typedef int gpio_t;
#define gpio_read_fast(pin) gpio_##pin
#define gpio_set_fast(pin, value) host_write(value)
static inline int host_write(int value) { (void)value; return 0; }
""")
            (headers / "adc.h").write_text("typedef int adc_t; extern adc_t adc0, adc1; float adc_read(const adc_t *, const char *);")
            (headers / "pwm.h").write_text("extern struct { int (*set)(unsigned); } pwm20;")
            for rte, adc0, adc1, pwm in [(0,0,0,0), (1,0,0,1), (1,1,0,0), (1,1,1,0)]:
                with self.subTest(rte=rte, adc0=adc0, adc1=adc1, pwm=pwm):
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-fsyntax-only",
                        "-I", tmp, "-I", SRC / "include", "-I", GEN / "rte", "-I", BOARD,
                        "-DCONFIG_CANIF=1", "-DCONFIG_DBC=1",
                        f"-DCONFIG_EVB_RTE={rte}", f"-DCONFIG_DRIVER_PWM2={pwm}",
                        f"-DCONFIG_DRIVER_ADC0={adc0}", f"-DCONFIG_DRIVER_ADC1={adc1}",
                        TASKS / "evb_io.c"], check=True)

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
uint32_t time_now_ms(void);
""")
            exe = root / "sparse.exe"
            subprocess.run([
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                "-I", root, "-I", SRC / "include", "-I", TASKS, "-I", DBC,
                "-I", GEN, "-I", GEN / "rte", "-I", SRC / "mid/canif",
                HERE / "comm_sparse.c", TASKS / "comm.c", SRC / "mid/canif/canif.c", SRC / "mid/canif/can_buf_rx.c", SRC / "mid/canif/can_buf_tx.c",
                "-o", exe], check=True)
            subprocess.run([exe], check=True, timeout=5)
