"""Compile and verify the actual read-only version decoder and role bindings."""
import ctypes as c
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib

BOOT = Path(__file__).resolve().parents[1]
ROOT = BOOT.parents[1]
MID = ROOT / "src/mid"
APP = ROOT / "project/app/app/diag"
COMMON = MID / "boot"
EVB = ROOT / "src/boards/cvm0146_evb/diag"
LEGACY = BOOT / "tests/legacy_readonly"
CC = os.environ.get("CC", "gcc")
FLAGS = ["-std=c99", "-pedantic", "-Wall", "-Wextra", "-Werror"]
SIZE = 48
B0, A0 = 0xB0, 0xA0


def record(role, version, digest):
    data = b"UFVR" + bytes((1, SIZE, role, 0, *version, 0)) + digest
    assert len(data) == 44
    return data + struct.pack("<I", zlib.crc32(data))


class Info(c.Structure):
    _fields_ = [("software", c.c_uint8 * 4), ("build_id", c.c_uint8 * 4)]


class RecordTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        lib = Path(cls.tmp.name) / ("version.dll" if os.name == "nt" else "version.so")
        subprocess.run([CC, *FLAGS, "-shared", "-fPIC", str(COMMON / "boot_version.c"),
                        "-o", str(lib)], check=True)
        cls.dll = c.CDLL(str(lib))
        cls.decode = cls.dll.boot_version_decode
        cls.decode.argtypes = [c.c_void_p, c.c_size_t, c.c_uint8, c.POINTER(Info)]
        cls.decode.restype = c.c_bool

    @classmethod
    def tearDownClass(cls):
        if os.name == "nt":
            import _ctypes
            _ctypes.FreeLibrary(cls.dll._handle)
        cls.tmp.cleanup()

    def verify(self, data, role, expected, length=None):
        out = Info()
        c.memset(c.byref(out), 0xA5, c.sizeof(out))
        n = len(data) if length is None else length
        if expected is None:
            self.assertFalse(self.decode(data, n, role, c.byref(out)))
            self.assertEqual(bytes(out), b"\xA5" * 8)
        else:
            self.assertTrue(self.decode(data, n, role, c.byref(out)))
            self.assertEqual(bytes(out), expected)

    def test_distinct_versions(self):
        for role, version in ((B0, (2, 3, 4)), (A0, (7, 8, 9))):
            digest = hashlib.sha256(bytes((role,))).digest()
            data = record(role, version, digest)
            self.verify(data, role, bytes((1, *version)) + digest[:4])
            other = A0 if role == B0 else B0
            self.verify(data, other, None)
            self.verify(data, 0, None)

    def test_every_single_bit_error(self):
        data = record(B0, (2, 3, 4), hashlib.sha256(b"source").digest())
        for byte in range(SIZE):
            for bit in range(8):
                damaged = bytearray(data)
                damaged[byte] ^= 1 << bit
                self.verify(bytes(damaged), B0, None)

    def test_bad_fields_even_with_valid_crc(self):
        good = record(B0, (1, 2, 3), hashlib.sha256(b"inputs").digest())
        for offset, value in ((0, 0), (4, 2), (5, 47), (6, A0), (7, 1), (11, 1)):
            invalid = bytearray(good[:44])
            invalid[offset] = value
            invalid += struct.pack("<I", zlib.crc32(invalid))
            self.verify(bytes(invalid), B0, None)
        for digest in (bytes(32), b"\xff" * 32):
            self.verify(record(B0, (1, 2, 3), digest), B0, None)

    def test_blank_null_truncated(self):
        data = record(A0, (1, 2, 3), hashlib.sha256(b"inputs").digest())
        for length in range(SIZE):
            self.verify(data, A0, None, length)
        self.verify(data + b"\x00", A0, None)
        self.verify(bytes(SIZE), A0, None)
        self.verify(b"\xff" * SIZE, A0, None)
        info = Info()
        self.assertFalse(self.decode(None, SIZE, A0, c.byref(info)))
        self.assertFalse(self.decode(data, SIZE, A0, None))


class RoleWireTest(unittest.TestCase):
    def test_actual_roles(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "role_diag.exe"
            includes = (APP, ROOT / "project/app/board", COMMON, EVB, LEGACY, MID / "isotp", MID / "uds/stack", MID / "uds/user")
            sources = (BOOT / "tests/test_evb_diag.c", COMMON / "boot_version.c",
                       EVB / "evb_diag.c", LEGACY / "boot_diag.c", APP / "app_diag.c",
                       MID / "uds/stack/uds.c", MID / "uds/user/uds_service10.c",
                       MID / "uds/user/uds_service22.c",
                       MID / "isotp/isotp.c")
            cmd = [CC, *FLAGS, "-DUDS_MAX_PAYLOAD_SIZE=258", "-DUDS_RSP_LEN_MAX=8"]
            for directory in includes:
                cmd += ["-I", str(directory)]
            subprocess.run(cmd + [str(path) for path in sources] + ["-o", str(exe)],
                           check=True, timeout=60)
            subprocess.run([exe], check=True, timeout=5)


if __name__ == "__main__":
    unittest.main(verbosity=2)