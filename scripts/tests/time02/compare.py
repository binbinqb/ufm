"""Linux Host comparison. Does not write target configuration or build files."""
from pathlib import Path
import statistics
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def run(*args):
    return subprocess.check_output(args, cwd=ROOT, text=True)


def compare(tmp):
    for name in ("ulp/config.h", "ulp/console.h", "shell/ansi.h", "intrinsics.h"):
        path = tmp / name
        path.parent.mkdir(exist_ok=True)
        path.touch()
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
    source = (ROOT / "src/lib/sys/sys.c").read_text()
    (tmp / "update.inc").write_text(source[source.index("void sys_update(void)"):
                                           source.index("__weak void sys_mdelay")])
    flags = ["gcc", "-std=c99", "-O2", "-Dtypeof=__typeof__", "-Wno-pointer-to-int-cast",
             "-DCONFIG_CORE_CM4=1", "-I", tmp, "-I", "src/include"]
    print(run("gcc", "-dumpmachine").strip(), run("gcc", "-dumpfullversion").strip())
    for name, timer in [("current", ROOT / "src/lib/sys/sys_timer.c"), ("array", HERE / "array.c")]:
        obj = tmp / (name + ".o")
        exe = tmp / name
        run(*flags, "-c", timer, "-o", obj)
        print(run("size", obj).strip())
        for enabled in (0, 1):
            run(*flags, f"-DCONFIG_SYS_TIMER={enabled}", "scripts/tests/sys_runtime.c", obj, "-o", exe)
            run(exe)
        run(*flags, "-DTIME03_ARRAY=" + str(int(name == "array")), "-no-pie", HERE / "bench.c", obj, "-o", exe)
        samples = {}
        for iteration in range(5):
            for line in run(exe).splitlines():
                key, value = line.split(" ", 1)
                if key == "tie":
                    if iteration == 0:
                        print(line)
                else:
                    samples.setdefault(key, []).append(float(value))
        print("ns per operation", {k: statistics.median(v) for k, v in samples.items()})


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        compare(Path(folder))
