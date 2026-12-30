"""用 AC6 独立生成 SRAM Driver，不引用产品工程或访问硬件。"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[2] / "src"
SDK = SRC / "cpu/cvm0146/sdk"
BASE = 0x20008000


def record(kind, address, data=b""):
    body = bytes([len(data) + 5]) + address.to_bytes(4, "big") + data
    return "S" + kind + (body + bytes([~sum(body) & 255])).hex().upper()


def build(ac6, out):
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)

        def run(tool, *args):
            subprocess.run([ac6 / (tool + ".exe"), *args], cwd=work, check=True)

        for path in (HERE / "driver.c", SDK / "drivers/flash/flash_drv.c"):
            run("armclang", "--target=arm-arm-none-eabi", "-mcpu=cortex-m4", "-mthumb",
                "-mfloat-abi=soft", "-std=c99", "-Oz", "-ffunction-sections", "-fdata-sections",
                "-DMCU_CVM0146FMLQ", "-I", SDK, "-I", SDK / "reg", "-I", SRC / "mid/boot",
                "-c", path, "-o", path.stem + ".o")
        run("armlink", "--entry=fd_run", "--scatter", HERE / "driver.sct", "--no_scanlib",
            "--map", "--symbols", "--list=driver.map", "driver.o", "flash_drv.o", "-o", "driver.axf")
        run("fromelf", "--bin", "--output=driver.bin", "driver.axf")
        run("fromelf", "--text", "-c", "--output=driver.dis", "driver.axf")
        binary = (work / "driver.bin").read_bytes()
        entry = int.from_bytes((work / "driver.axf").read_bytes()[24:28], "little")
        if entry != BASE + 1 or not 0 < len(binary) <= 8192:
            raise ValueError("unexpected driver entry or image length")
        lines = [record("3", BASE + i, binary[i:i+32]) for i in range(0, len(binary), 32)]
        lines.append(record("7", entry))
        (work / "driver.srec").write_text("\n".join(lines) + "\n", encoding="ascii")
        for ext in ("srec", "axf", "map", "bin", "dis"):
            filename = "driver." + ext
            (out / filename).write_bytes((work / filename).read_bytes())
        info = dict(abi=1, base=BASE, entry=entry, buffer=0x2000A000, length=len(binary),
                    sha256=hashlib.sha256(binary).hexdigest(), execution_authorized=False)
        (out / "driver.json").write_text(json.dumps(info, indent=2), encoding="ascii")
        print(info)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ac6", type=Path, default=Path("C:/app/Keil_v5/ARM/ARMCLANG/bin"))
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    build(args.ac6.resolve(), args.out.resolve())
