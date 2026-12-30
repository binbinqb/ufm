"""Compile the host-only owner against the real shared UDS and existing Boot core."""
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
for directory in (BOOT / "tests/legacy_protocol", BOOT / "bootloader/upgrade", MID / "boot", MID / "isotp", MID / "uds/stack", MID / "uds/user"):
    FLAGS += ["-I", str(directory)]


class SharedBootOwner(unittest.TestCase):
    def test_host_only_guard(self):
        # Product builds must not accidentally consume the prototype.
        result = subprocess.run([CC, *FLAGS, "-E", str(BOOT / "tests/host_boot_owner.c")],
                                capture_output=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"Host transaction prototype must not be built into a target",
                      result.stderr)

    def test_actual_common_dispatch_and_transaction(self):
        files = (BOOT / "tests/test_boot_owner.c", BOOT / "tests/host_boot_owner.c",
                 BOOT / "tests/legacy_protocol/boot_protocol.c", BOOT / "bootloader/upgrade/boot_image.c",
                 MID / "isotp/isotp.c", MID / "uds/stack/uds.c",
                 MID / "uds/user/uds_service22.c")
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "owner.exe"
            subprocess.run([CC, *FLAGS, "-DUFM_BL04A_HOST_TEST", "-DUFM_U6_LEGACY_PROTOCOL_TEST", *map(str, files),
                            "-o", str(exe)], check=True, timeout=60)
            subprocess.run([exe], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main(verbosity=2)