"""Compile real checked operations; substitute only controller effects."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[1] / "src"
SDK = SRC / "cpu/cvm0146/sdk"
HISTORICAL_ROOT = os.environ.get("UFM_FLASH_HISTORICAL_ROOT")
CLEAR = {"ProtViolF": "PVIOL", "AccErrF": "ACCERR", "RdColF": "RDCOLERR",
         "FtfcSecF": "FTFC_SECF", "FtfcDedF": "FTFC_DEDF", "AhbSecF": "AHB_SECF",
         "AhbDedF": "AHB_DEDF", "RspErrF": "RSPERR"}

def sources(src, historical):
    files = [src / "cpu/cvm0146/sdk/drivers/flash/flash_drv.c",
             src / "drivers/flash/flash_cvm0146.c"]
    if not historical:
        files.append(src / "drivers/flash/flash_ftfc_cvm0146.c")
    return files


def build(directory, checked=False, src=SRC, historical=False):
    sdk = src / "cpu/cvm0146/sdk"
    sys_h = directory / "ulp/sys.h"
    sys_h.parent.mkdir(exist_ok=True)
    sys_h.write_text('#pragma once\n#include "flash_drv.h"\n#define CONFIG_CPU_CVM0146 1\n'
                     '#include "CVM014x_features.h"\ntypedef struct { FlashDrvType flashDrv; } Mcu;\n'
                     'extern Mcu cvm_mcu;\n', encoding="ascii")
    h = '#pragma once\n#include "' + (sdk / "reg/ftfc_reg.h").as_posix() + '"\n'
    # All unmodified FCCOB fields and status getters use the vendor register layout.
    h += ('uint8_t host_ready(const FtfcRegType *);\nvoid host_launch(FtfcRegType *, uint8_t);\n'
          'uint32_t host_snapshot(const FtfcRegType *);\n#define FtfcReg_ReadFstat host_snapshot\n#define FTFC_READ_FSTAT host_snapshot\n'
          '#define FtfcReg_SetFstatCcifClr(r,v) ((void)(r),(void)(v))\n'
          '#define FtfcReg_GetFstatCcif host_ready\n#define FtfcReg_SetFstatCcif host_launch\n')
    for name in CLEAR:
        h += (f'static inline void model_clear_{name}(FtfcRegType *r, uint8_t v) {{\n'
              f'    FtfcRegType written = {{0}}; FtfcReg_SetFstat{name}(&written,v);\n'
              '    r->FSTAT &= ~written.FSTAT;\n}\n'
              f'#define FtfcReg_SetFstat{name} model_clear_{name}\n')
    (directory / "ftfc_reg.h").write_text(h, encoding="ascii")
    exe = directory / "storage_flash.exe"
    args = ["gcc", "-DMCU_CVM0146FMLQ", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
            "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast", "-Wno-unused-parameter",
            "-I", directory, "-I", src / "include", "-I", sdk / "drivers/flash",
            "-I", sdk, "-I", sdk / "reg", "-I", src / "drivers/flash",
            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
    if checked:
        args += ["-DTEST_CHECKED", "-DFLASHDRV_CHECKED_POLL_LIMIT=8"]
    if historical:
        args += ["-DTEST_HISTORICAL_DRIVER"]
    subprocess.run(args + [HERE / "flash_cvm0146_test.c", *sources(src, historical), "-o", exe], check=True)
    return exe

CASES = ["blank","data","access","erase-gate","stuck","prebusy","endpoints","reject","multi-error","priority","quarantine","program-read","prefix","post-erase","read-ecc","program-timeout","erase-timeout","legacy-sdk","eee", "bus-sticky", "autoload", "board-fstat", "ahb-read", "prior-sec", "ecc-during-prepare", "bus-during-prepare", "ecc-at-launch", "command-w1c", "ownership", "irq-window", "suspend-during-erase"]

ADDED_CASES = ["program-verify-timeout", "read-preflight-timeout", "read-verify-timeout"]


def run_case(exe, case):
    image = exe.parent / "medium.bin"
    completed = subprocess.run([exe, case, image], check=True, timeout=3, capture_output=True)
    print(completed.stdout.decode("ascii").splitlines()[-1])
    return completed.stdout, image.read_bytes()


class TestCheckedDFlash(unittest.TestCase):
    def test_commands(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = build(Path(directory), checked=True)
            results = {}
            for case in CASES + ADDED_CASES:
                if case == "legacy-sdk":
                    continue  # Historical only: ordinary SDK commands must not be linked now.
                with self.subTest(case=case):
                    results[case] = run_case(exe, case)
            if HISTORICAL_ROOT:
                # Historical SDK sources must be a clean, checked baseline checkout.
                old = Path(directory) / "historical"
                old.mkdir()
                baseline = build(old, checked=True, src=Path(HISTORICAL_ROOT) / "src", historical=True)
                for case in CASES + ADDED_CASES:
                    with self.subTest(historical=case):
                        reference = run_case(baseline, case)
                        if case != "legacy-sdk":
                            self.assertEqual(reference, results[case], case)

if __name__ == "__main__":
    unittest.main()
