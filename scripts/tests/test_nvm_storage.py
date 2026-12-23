"""Run storage fault-path regressions without a board or real flash."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
NVM = ROOT / "src/mid/nvm"
FLASH_HEADER = """\
#ifndef HOST_NVM_FLASH_H
#define HOST_NVM_FLASH_H
#include <stdint.h>
#include <stddef.h>
#define CVM_DFLASH_BASE 0x10000000U
#define FLASH_PAGE_SZ 1024
#define FLASH_BYTES (128U * 1024U)
int flash_is_blank(const void *, size_t);
int flash_Erase(const void *, size_t);
int flash_Write(const void *, const void *, size_t);
int flash_Read(void *, const void *, size_t);
#endif
"""


class NvmStorage(unittest.TestCase):
    def test_storage(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            (tmp / "ulp").mkdir()
            (tmp / "ulp/flash.h").write_text(FLASH_HEADER, encoding="ascii")
            exe = tmp / "nvm-test.exe"
            sources = ["nvm.c", "nvm_block.c", "nvm_queue.c", "nvm_statemachine.c",
                       "fee/fee.c", "fee/fee_initialization.c"]
            subprocess.run([
                "gcc", "-std=gnu11", "-O0", "-Werror=implicit-function-declaration",
                "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast",
                "-I", str(tmp), "-I", str(NVM), str(ROOT / "scripts/tests/nvm_storage.c"),
                *(str(NVM / source) for source in sources), "-o", str(exe),
            ], cwd=tmp, check=True)

            for case in ("good", "payload", "crc", "readback", "no_crc",
                         "marker0", "marker1", "marker2", "marker3",
                         "spare0", "spare1", "spare2", "spare3", "backup_recovery"):
                with self.subTest(case=case):
                    subprocess.run([str(exe), case], cwd=tmp, check=True, timeout=5)

            # A different process reloads only the two simulated sectors, never the original C globals.
            def run(*args):
                subprocess.run([exe, *args], cwd=tmp, check=True, timeout=5)

            for case, after_restart in (("write-ok", "B"), ("write-data", "A"),
                                        ("write-index", "A"), ("refuse-submit", "A"),
                                        ("fee-unavailable", "A"), ("busy-to-error", "A"),
                                        ("pending-write-error", "A"), ("before-read-error", "B"),
                                        ("pending-read-error", "B"), ("read-io", "B"), ("read-crc", "B")):
                with self.subTest(immediate=case):
                    image = tmp / (case + ".bin")
                    run(case, image)
                    run("restart", image, after_restart)

            run("fee-events")
            run("redundant-readback")
            pending, flushed = tmp / "before-flush.bin", tmp / "after-flush.bin"
            run("deferred", pending, flushed)
            run("restart", pending, "A")
            run("restart", flushed, "B")


if __name__ == "__main__":
    unittest.main()
