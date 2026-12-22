"""在主机上运行转向灯测试；CAN 只走到模拟 CanIf，不访问硬件。"""
from pathlib import Path
import shutil
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
PRODUCT = HERE.parent
SRC = PRODUCT.parents[1] / "src"


def run(command):
    subprocess.run(command, check=True, timeout=30)


def gcc(output, *sources, includes=()):
    command = [
        "gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
    ]
    for include in includes:
        command += ["-I", str(include)]
    command += [str(source) for source in sources]
    command += ["-o", str(output)]
    run(command)


def main():
    if not shutil.which("gcc"):
        raise SystemExit("需要 gcc")
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        # CanIf 头文件会引入完整的板级 ulp/sys.h。主机只给 CAN 帧和队列所需定义。
        include = root / "host_include"
        (include / "ulp").mkdir(parents=True)
        (include / "ulp/sys.h").write_text(
            "#pragma once\n"
            "#include <stdbool.h>\n"
            "#include <stddef.h>\n"
            "#include <stdint.h>\n"
            "#define CONFIG_CPU_CVM0146 1\n"
            "#define CONFIG_CANIF_RX_QUEUE_SIZE 4\n"
            "#define CONFIG_CANIF_TX_QUEUE_SIZE 4\n",
            encoding="utf-8",
        )

        button_test = root / "test_button.exe"
        gcc(button_test, HERE / "test_button.c", PRODUCT / "button.c",
            PRODUCT / "turn_lamp.c", includes=[PRODUCT])
        run([str(button_test)])
        print("test_button: OK")

        generated = PRODUCT / "generated"
        sources = [
            HERE / "test_bus.c",
            PRODUCT / "comm.c",
            PRODUCT / "lamp_signals.c",
            PRODUCT / "turn_lamp.c",
            PRODUCT / "button.c",
            *sorted(generated.glob("*.c")),
            generated / "rte/app_signals.c",
            SRC / "mid/dbc/dbc_comm.c",
            SRC / "mid/dbc/dbc_rx.c",
            SRC / "mid/dbc/dbc_tx.c",
        ]
        bus_test = root / "test_bus.exe"
        gcc(
            bus_test, *sources,
            includes=[
                include,
                generated,
                generated / "rte",
                PRODUCT,
                SRC / "include",
                SRC / "mid/canif",
                SRC / "mid/dbc",
            ],
        )
        run([str(bus_test)])
        print("test_bus: OK")


if __name__ == "__main__":
    main()
