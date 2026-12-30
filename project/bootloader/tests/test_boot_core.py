"""Run the U5 reference dispatcher and shared image code on the NOR model."""
import binascii
import ctypes as c
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

BOOT = Path(__file__).resolve().parents[1]
ROOT = BOOT / "bootloader/upgrade"
LEGACY = BOOT / "tests/legacy_protocol"
COMMON = BOOT.parents[1] / "src/mid/boot"
BASE, LIMIT, META, SECTOR = 0x10000, 0xEF800, 0xEF800, 2048
MAXLEN = LIMIT - BASE
U8, U32 = c.c_uint8, c.c_uint32
P8 = c.POINTER(U8)
READ = c.CFUNCTYPE(c.c_bool, c.c_void_p, U32, P8, U32)
ERASE = c.CFUNCTYPE(c.c_bool, c.c_void_p, U32)
WRITE = c.CFUNCTYPE(c.c_bool, c.c_void_p, U32, P8)
VECTOR = c.CFUNCTYPE(c.c_bool, c.c_void_p, U32, U32, U32)


class Flash(c.Structure):
    _fields_ = [("ctx", c.c_void_p), ("read", READ), ("erase", ERASE),
                ("write", WRITE), ("vectors", VECTOR)]


class Reply(c.Structure):
    _fields_ = [("data", U8 * 8), ("length", U8)]


def payload(size=528, seed=7):
    return struct.pack("<II", 0x20001800, BASE + 9) + bytes(
        (i * 19 + seed) & 255 for i in range(size - 8))


def download(size, addr=BASE):
    return bytes.fromhex("34 00 44") + struct.pack(">II", addr, size)


def crc_request(data):
    return b"\x37" + struct.pack(">I", binascii.crc32(data))


class Model:
    """Callbacks reject reads/writes outside the single-slot windows."""

    def __init__(self, dll):
        self.dll = dll
        self.mem = bytearray([255]) * 0x100000
        self.errors = []
        self.reset_events()
        self.flash = Flash(None, READ(self.read), ERASE(self.erase),
                           WRITE(self.write), VECTOR(self.vectors))
        self.obj = dll.ctx_allocate()
        self.init(True)

    def reset_events(self):
        self.log = []
        self.cut = 0
        self.tear = 0
        self.drop_result = False
        self.corrupt_program = False

    def step(self, op, addr, n):
        self.log.append((op, addr, n))
        return self.cut == len(self.log)

    def read(self, ctx, addr, out, count):
        if not (BASE <= addr < META + SECTOR and count <= META + SECTOR - addr):
            self.errors.append(("read outside", addr, count))
            return False
        if self.step("read", addr, count):
            return False
        c.memmove(out, bytes(self.mem[addr:addr + count]), count)
        return True

    def erase(self, ctx, addr):
        if addr % SECTOR or not (BASE <= addr <= META):
            self.errors.append(("erase outside", addr))
            return False
        if self.step("erase", addr, SECTOR):
            count = SECTOR if self.drop_result else self.tear
            self.mem[addr:addr + count] = b"\xff" * count
            return False
        self.mem[addr:addr + SECTOR] = b"\xff" * SECTOR
        return True

    def write(self, ctx, addr, p):
        if addr % 256 or not (BASE <= addr <= LIMIT - 256 or addr == META):
            self.errors.append(("write outside", addr))
            return False
        new = bytes(p[:256])
        if any((a & b) != b for a, b in zip(self.mem[addr:addr + 256], new)):
            self.errors.append(("nonblank program", addr))
            return False
        if self.step("write", addr, 256):
            count = 256 if self.drop_result else self.tear
            self.mem[addr:addr + count] = new[:count]
            return False
        self.mem[addr:addr + 256] = new
        if self.corrupt_program:
            self.mem[addr + 255] ^= 1
        return True

    def vectors(self, ctx, sp, entry, length):
        if self.step("vectors", BASE, length):
            return False
        return 0x20000000 < sp <= 0x20008000

    def qualified(self):
        n = U32(0x12345678)
        ok = self.dll.boot_image_valid(c.byref(self.flash), c.byref(n))
        if not ok and n.value != 0x12345678:
            self.errors.append("failed read clobbered length")
        return bool(ok)

    def init(self, gate, valid=False):
        self.dll.boot_protocol_init(self.obj, c.byref(self.flash), gate, valid)

    def request(self, data):
        buf = (U8 * len(data)).from_buffer_copy(data)
        r = Reply()
        self.dll.boot_protocol_request(self.obj, buf, len(data), c.byref(r))
        return bytes(r.data[:r.length])

    def poll(self):
        r = Reply()
        for _ in range(5000):
            self.dll.boot_protocol_poll(self.obj, c.byref(r))
            if r.length:
                return bytes(r.data[:r.length])
        raise AssertionError("no terminal response")

    def run(self, data, block=256):
        if self.request(bytes.fromhex("10 02"))[0] != 0x50:
            return False
        if self.request(download(len(data))) != bytes.fromhex("7f 34 78"):
            return False
        if self.poll() != bytes.fromhex("74 20 01 02"):
            return False
        for k, offset in enumerate(range(0, len(data), block)):
            seq = (k + 1) & 255
            if self.request(bytes([0x36, seq]) + data[offset:offset + block]) != bytes([0x76, seq]):
                return False
        if self.request(crc_request(data)) != bytes.fromhex("7f 37 78"):
            return False
        return self.poll() == b"\x77"


class CoreTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = Path(cls.tmp.name)
        (t / "abi.c").write_text('#include "boot_protocol.h"\n'
            'static boot_protocol_t obj;\nvoid *ctx_allocate(void){return &obj;}\n')
        lib = t / ("core.dll" if os.name == "nt" else "core.so")
        subprocess.run([os.environ.get("CC", "gcc"), "-std=c99", "-pedantic", "-Wall",
            "-Wextra", "-Werror", "-O2", "-shared", "-fPIC", "-DUFM_U6_LEGACY_PROTOCOL_TEST",
            "-I", str(LEGACY), "-I", str(ROOT), "-I", str(COMMON),
            str(t / "abi.c"), str(ROOT / "boot_image.c"), str(LEGACY / "boot_protocol.c"),
            "-o", str(lib)], check=True)
        cls.dll = c.CDLL(str(lib))
        cls.dll.ctx_allocate.restype = c.c_void_p
        cls.dll.boot_protocol_init.argtypes = [c.c_void_p, c.POINTER(Flash), c.c_bool, c.c_bool]
        cls.dll.boot_protocol_request.argtypes = [c.c_void_p, P8, c.c_uint16, c.POINTER(Reply)]
        cls.dll.boot_protocol_poll.argtypes = [c.c_void_p, c.POINTER(Reply)]
        cls.dll.boot_image_valid.argtypes = [c.POINTER(Flash), c.POINTER(U32)]
        cls.dll.boot_image_valid.restype = c.c_bool

    @classmethod
    def tearDownClass(cls):
        if os.name == "nt":
            import _ctypes
            _ctypes.FreeLibrary(cls.dll._handle)
        cls.tmp.cleanup()

    def setUp(self):
        self.m = Model(self.dll)

    def tearDown(self):
        self.assertEqual(self.m.errors, [])

    def test_reset_after_commit_only(self):
        m = self.m
        reset = bytes.fromhex("11 01")
        self.assertEqual(m.request(reset), bytes.fromhex("7F 11 22"))
        self.assertTrue(m.run(payload(264)))
        self.assertEqual(m.request(bytes.fromhex("11 03")), bytes.fromhex("7F 11 12"))
        self.assertEqual(m.request(reset), bytes.fromhex("51 01"))

    def test_permission_and_ids(self):
        m = self.m
        m.init(False)
        self.assertEqual(m.request(bytes.fromhex("22 F1 89")), bytes.fromhex("62 F1 89 B0 01 00 00"))
        self.assertEqual(m.request(bytes.fromhex("22 F1 A0")), bytes.fromhex("62 F1 A0 00 00 00"))
        for p in (b"\x10\x02", download(32), b"\x36\x01" + bytes(8), b"\x37" + bytes(4)):
            self.assertEqual(m.request(p)[2], 0x22)
        self.assertFalse(m.log)

    def test_address_size_and_reentry(self):
        m = self.m
        self.assertEqual(m.request(download(16))[2], 0x24)
        m.request(b"\x10\x02")
        for addr, n in ((0, 16), (BASE+8, 16), (META, 16), (0xffffffff, 16),
                        (BASE, 0), (BASE, 8), (BASE, 17), (BASE, MAXLEN+8),
                        (BASE, 0xffffffff)):
            self.assertEqual(m.request(download(n, addr))[2], 0x31)
        self.assertFalse(m.log)
        self.assertEqual(m.request(download(16))[2], 0x78)
        for req in [b"\x10\x02", download(16), b"\x36\x01" + bytes(8), b"\x37" + bytes(4)]:
            self.assertEqual(m.request(req)[2], 0x21)
        self.assertFalse(m.log)

    def test_crc_independent_and_wrap(self):
        m = self.m
        self.assertEqual(binascii.crc32(b"123456789"), 0xCBF43926)
        data = payload(256 * 256 + 16)
        self.assertTrue(m.run(data))  # FF -> 00 -> 01.
        self.assertTrue(m.qualified())
        self.assertEqual(m.mem[META:META+8], struct.pack("<II", len(data), binascii.crc32(data)))
        m.mem[BASE+12] ^= 0x80
        self.assertFalse(m.qualified())

    def test_window_maximum_and_reserved_sentinels(self):
        m = self.m
        m.mem[:BASE] = bytes([0x37])*BASE
        m.mem[META+SECTOR:] = bytes([0x82])*(0x100000-META-SECTOR)
        self.assertTrue(m.run(payload(MAXLEN)))
        self.assertTrue(m.qualified())
        self.assertEqual(m.mem[:BASE], bytes([0x37])*BASE)
        self.assertEqual(m.mem[META+SECTOR:], bytes([0x82])*(0x100000-META-SECTOR))

    def test_bad_blocks_require_restart(self):
        m = self.m
        for bad, nrc in ((b"\x36\x02"+bytes(16), 0x73), (b"\x36\x01"+bytes(7), 0x31),
                         (b"\x36\x01"+bytes(24), 0x31), (b"\x36\x01", 0x13),
                         (b"\x36\x01"+bytes(264), 0x13), (b"\x37"+bytes(4), 0x24)):
            m.request(b"\x10\x02")
            m.request(download(16))
            m.poll()
            self.assertEqual(m.request(bad)[2], nrc)
            self.assertEqual(m.request(download(16))[2], 0x24)
            self.assertFalse(m.qualified())
        self.assertTrue(m.run(payload(16)))

    def test_fixed_section_and_readback(self):
        m = self.m
        data = payload(528)
        m.request(b"\x10\x02")
        m.request(download(len(data)))
        self.assertEqual(m.poll(), bytes.fromhex("74 20 01 02"))
        before = len(m.log)
        self.assertEqual(m.request(b"\x36\x01" + data[:8])[2], 0x31)
        self.assertEqual(len(m.log), before)
        self.assertFalse(m.qualified())
        m.init(True)
        self.assertTrue(m.run(data))
        self.assertEqual(m.mem[BASE+len(data):BASE+768], b"\xff" * 240)
        self.assertEqual(m.mem[META+16:META+256], b"\xff" * 240)
        self.assertEqual(m.mem[BASE:BASE+len(data)], data)
        self.assertTrue(m.qualified())
        m.init(True)
        m.request(b"\x10\x02")
        m.request(download(16))
        self.assertEqual(m.poll(), bytes.fromhex("74 20 01 02"))
        m.corrupt_program = True
        self.assertEqual(m.request(b"\x36\x01" + payload(16)),
                         bytes.fromhex("7f 36 72"))
        self.assertFalse(m.qualified())

    def test_bad_vectors_and_exit_crc(self):
        m = self.m
        for sp, pc in ((0, BASE+9), (0x20000001, BASE+9), (0x20001800, BASE+8),
                       (0x20001800, BASE+1), (0x20001800, BASE+17)):
            self.assertFalse(m.run(struct.pack("<II", sp, pc) + bytes(8)))
            self.assertFalse(m.qualified())
        data = payload(16)
        m.request(b"\x10\x02")
        m.request(download(16))
        m.poll()
        m.request(b"\x36\x01" + data)
        m.request(b"\x37" + bytes(4))
        self.assertEqual(m.request(b"\x10\x02")[2], 0x21)
        self.assertEqual(m.poll(), bytes.fromhex("7f 37 72"))
        self.assertFalse(m.qualified())

    def test_failure_at_every_operation(self):
        m = self.m
        old = payload(528, 1)
        new = payload(528, 2)
        self.assertTrue(m.run(old))
        snapshot = bytes(m.mem)
        m.reset_events()
        self.assertTrue(m.run(new))
        baseline = list(m.log)
        self.assertEqual(baseline[0], ("erase", META, SECTOR))
        self.assertEqual(baseline[1], ("erase", BASE, SECTOR))
        marker = baseline.index(("write", META, 256))
        self.assertEqual(marker, len(baseline) - 2)
        self.assertEqual(baseline[-1], ("read", META, 256))
        for cut, (op, addr, _) in enumerate(baseline, start=1):
            for tear, completed in [(0, False), (7, False), (15, False), (16, False), (0, True)]:
                with self.subTest(cut=cut, op=op, addr=addr, tear=tear, completed=completed):
                    m.mem[:] = snapshot
                    m.reset_events()
                    m.init(True, True)
                    m.cut, m.tear, m.drop_result = cut, tear, completed
                    self.assertFalse(m.run(new))
                    self.assertEqual(len(m.log), cut)
                    m.reset_events()
                    # If metadata erase never changed a bit the OLD image can survive.
                    # This byte model may retain a complete 16-byte marker even
                    # when the section command reports failure. Only independent
                    # full cold qualification decides; physical ECC is not modeled.
                    old_survives = cut == 1 and not completed and not tear
                    new_committed = (cut == len(baseline) or
                                     (cut == marker + 1 and (completed or tear >= 16)))
                    cold = m.qualified()
                    self.assertEqual(cold, old_survives or new_committed)
                    if cold:
                        expected = old if old_survives else new
                        self.assertEqual(m.mem[BASE:BASE+len(expected)], expected)
                    m.init(True, cold)
                    self.assertTrue(m.run(new))
                    self.assertTrue(m.qualified())


if __name__ == "__main__":
    unittest.main(verbosity=2)
