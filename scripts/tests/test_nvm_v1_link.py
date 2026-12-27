"""Link the V1 product binding as separate objects, with RAM-backed Flash."""
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_nvm_storage import NVM, ROOT, prepare_host_flash


class V1Link(unittest.TestCase):
    def test_binding(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            prepare_host_flash(tmp)
            flags = ["gcc", "-std=gnu11", "-Werror=implicit-function-declaration",
                     "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast",
                     "-I", tmp, "-I", ROOT / "src/include", "-I", NVM]
            sources = ["nvm.c", "ufm_nvm_queue.c", "nvm_block.c", "nvm_statemachine.c",
                       "nvm_cvm0146.c", "nvm_fee_v1.c", "fee/fee.c", "fee/fee_initialization.c"]
            # Catch a missing or duplicate binding in the actual object list.
            objects = (NVM / "Makefile").read_text(encoding="utf8").split()
            for name in ("ufm_nvm_queue.o", "nvm_cvm0146.o", "nvm_fee_v1.o", "fee/"):
                self.assertEqual(objects.count(name), 1)
            exe = tmp / "link.exe"
            subprocess.run([*flags, Path(__file__).with_name("nvm_v1_link.c"),
                            *(NVM / name for name in sources), "-o", exe], cwd=tmp, check=True)
            subprocess.run([exe], check=True, timeout=5)
            # GCC has no Keil command section. Supply only the missing declarations.
            with (tmp / "ulp/sys.h").open("a", encoding="ascii") as header:
                header.write("typedef struct host_console console_t;\n"
                             "#define DECLARE_CMD(name) const cmd_t name\n")
            for shell, cmd in [(0, 0), (0, 1), (1, 0), (1, 1)]:
                with self.subTest(shell=shell, cmd=cmd):
                    obj = tmp / "binding.o"
                    subprocess.run([*flags, f"-DCONFIG_LIB_SHELL={shell}", f"-DCONFIG_NVM_CMD={cmd}",
                                    "-c", NVM / "nvm_cvm0146.c", "-o", obj], cwd=tmp, check=True)
                    symbols = subprocess.check_output(["nm", obj], text=True)
                    self.assertEqual("cmd_nvm_func" in symbols, bool(shell and cmd))
                    self.assertNotIn("Fee_", symbols)


if __name__ == "__main__":
    unittest.main()
