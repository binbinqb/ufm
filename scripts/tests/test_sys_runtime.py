"""Compile production timer code and the sys_update body with simulated IRQ registers."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SystemRuntime(unittest.TestCase):
    def test_runtime(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            for header in ("ulp/config.h", "ulp/console.h", "shell/ansi.h", "intrinsics.h"):
                path = tmp / header
                path.parent.mkdir(exist_ok=True)
                path.touch()
            # Host libc supplies the fixed-width types used by the list helpers.
            (tmp / "linux").mkdir()
            (tmp / "linux/types.h").write_text("#include <stdint.h>\n#include <asm/types.h>\n")
            (tmp / "ulp_cpu.h").write_text("""
#pragma once
#include <stdbool.h>
#include <stdint.h>
extern uint32_t mask;
#define __get_BASEPRI() mask
#define __set_BASEPRI(x) (mask = (x))
""")
            source = (ROOT / "src/lib/sys/sys.c").read_text(encoding="utf8")
            body = source[source.index("void sys_update(void)"):source.index("__weak void sys_mdelay")]
            (tmp / "update.inc").write_text(body, encoding="utf8")
            for enabled in (0, 1):
                with self.subTest(timer=enabled):
                    exe = tmp / "runtime.exe"
                    subprocess.run([
                        "gcc", "-std=c99", "-Dtypeof=__typeof__", "-O2", "-Werror=implicit-function-declaration",
                        "-Wno-pointer-to-int-cast", "-I", str(tmp), "-I", "src/include",
                        "-DCONFIG_CORE_CM4=1", f"-DCONFIG_SYS_TIMER={enabled}",
                        "scripts/tests/sys_runtime.c", "src/lib/sys/sys_timer.c",
                        "-o", str(exe),
                    ], cwd=ROOT, check=True)
                    subprocess.run([exe], cwd=tmp, check=True, timeout=5)

            (tmp / "shell/cmd.h").write_text("""
#define DECLARE_CMD(x) static struct {char *name; int (*fn)(int,char **); char *doc;} x
#define CMD_ERR_PARA "parameter"
#define CMD_ERR_NONE ""
#define cmd_error(e) return -1
#define htoi(text) strtoul(text, NULL, 16)
static int in_list_str(char *text, const char **names, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (!strcmp(text, names[i])) return i;
    return -1;
}
""")
            exe = tmp / "timer_shell"
            subprocess.run([
                "gcc", "-std=c99", "-Dtypeof=__typeof__", "-O2", "-Wno-pointer-to-int-cast",
                "-I", str(tmp), "-I", "src/include", "-DCONFIG_LIB_SHELL=1",
                "-DCONFIG_DRIVER_CONSOLE=1", "scripts/tests/sys_timer_shell.c", "-o", str(exe),
            ], cwd=ROOT, check=True)
            subprocess.run([exe], cwd=tmp, check=True, timeout=5)

    def test_board_status(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            (tmp / "ulp").mkdir()
            for name in ("sys", "adc", "can"):
                (tmp / "ulp" / (name + ".h")).touch()
            (tmp / "ulp" / "gpio.h").write_text(
                "#pragma once\n"
                "#define GPIO_NONE (-1)\n"
                "int gpio_cfg_h(int gpio);\n"
                "int gpio_set_h(int gpio, int high);\n",
                encoding="ascii",
            )
            for count in (0, 1, 4):
                with self.subTest(compiled_ports=count):
                    exe = tmp / f"board{count}.exe"
                    sources = ["scripts/tests/evb_board_status.c"]
                    if count > 0:
                        sources += ["src/drivers/can_trcv/can_trcv_tja1042.c"]
                    subprocess.run([
                        "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                        f"-DTEST_CAN_COUNT={count}", "-I", str(tmp),
                        "-I", "src/include",
                        "-I", "src/boards/cvm0146_evb", *sources,
                        "-o", str(exe),
                    ], cwd=ROOT, check=True)
                    subprocess.run([exe], cwd=tmp, check=True, timeout=5)

    def test_monitor_records(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "monitor.exe"
            subprocess.run([
                "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                "-I", "src/include", "scripts/tests/sys_monitor.c", "-o", str(exe),
            ], cwd=ROOT, check=True)
            subprocess.run([exe], cwd=folder, check=True, timeout=5)
