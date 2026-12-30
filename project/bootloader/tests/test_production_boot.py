"""Run the production Boot role against the U5 protocol reference on RAM."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

BOOT = Path(__file__).resolve().parents[1]
ROOT = BOOT.parents[1]
MID = ROOT / "src/mid"
CC = os.environ.get("CC", "gcc")
FLAGS = ["-std=c99", "-pedantic", "-Wall", "-Wextra", "-Werror",
         "-DUDS_MAX_PAYLOAD_SIZE=258", "-DUDS_RSP_LEN_MAX=8"]
INCLUDES = (BOOT / "bootloader/upgrade", BOOT / "bootloader/diag", MID / "boot",
            MID / "isotp", MID / "uds/stack", MID / "uds/user",
            BOOT / "board")
for directory in INCLUDES:
    FLAGS += ["-I", str(directory)]


class ProductionBoot(unittest.TestCase):
    def test_actual_role_and_reference(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            legacy = tmp / "legacy.o"
            subprocess.run([CC, *FLAGS, "-DUFM_U6_LEGACY_PROTOCOL_TEST",
                            "-Dboot_protocol_init=legacy_init",
                            "-Dboot_protocol_request=legacy_request",
                            "-Dboot_protocol_poll=legacy_poll",
                            "-c", str(BOOT / "tests/legacy_protocol/boot_protocol.c"),
                            "-o", str(legacy)], check=True, timeout=30)
            sources = (BOOT / "tests/test_production_boot.c",
                       BOOT / "bootloader/diag/boot_diag.c",
                       BOOT / "bootloader/upgrade/boot_protocol.c",
                       BOOT / "bootloader/upgrade/boot_image.c",
                       MID / "isotp/isotp.c", MID / "uds/stack/uds.c",
                       *(MID / f"uds/user/uds_service{sid}.c"
                         for sid in ("10", "11", "22", "34", "36", "37")))
            exe = tmp / "production.exe"
            subprocess.run([CC, *FLAGS, *map(str, sources), str(legacy), "-o", str(exe)],
                           check=True, timeout=60)
            subprocess.run([exe], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main(verbosity=2)
