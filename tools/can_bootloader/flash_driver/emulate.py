"""执行 AC6 生成的 Thumb 代码。仅在本进程建模 FTFC，禁止连接目标。"""
from pathlib import Path
import hashlib
import json
import re
import struct
import sys
import unittest
import zlib

from unicorn import (Uc, UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, UC_HOOK_CODE,
                     UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_PROT_EXEC, UC_PROT_READ)
from build import validate_image
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                              UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_PRIMASK)

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from srecord_image import SRecordImage

FTFC = 0x40020000
CODE = 0x20008000
BUFFER = 0x2000A000
READY = 0x101280
APP_START = 0x10000
APP_LAST_SECTOR = 0xEF000
COMMIT = 0xEF800
ABI_REPLY = 0x46440200


class DriverTest(unittest.TestCase):
    def setUp(self):
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        for base, size in [(CODE, 0x2000), (BUFFER, 4096), (0x2000D000, 4096),
                           (0x1FFF0000, 4096), (0xE000E000, 4096), (0xE0082000, 4096),
                           (0x4005F000, 4096), (FTFC, 4096), (0x14000000, 4096)]:
            self.cpu.mem_map(base, size)
        image = (folder / "driver.bin").read_bytes()
        self.cpu.mem_write(CODE, image)
        self.cpu.mem_protect(CODE, 0x2000, UC_PROT_READ | UC_PROT_EXEC)
        self.code_end = CODE + len(image)
        self.cpu.hook_add(UC_HOOK_CODE, self.check_fetch)
        self.cpu.mem_write(0xE000ED08, struct.pack("<I", 0x1FFF0400))
        self.cpu.mem_write(0x1FFF0408, struct.pack("<II", 0x1FFF0801, 0x1FFF0801))
        self.cpu.mem_write(BUFFER, bytes(range(256)))
        self.cpu.reg_write(UC_ARM_REG_PRIMASK, 1)
        self.status = READY
        self.sectors = {base: bytearray(2048) for base in (APP_START, APP_LAST_SECTOR, COMMIT)}
        self.sector = self.sectors[APP_START]
        self.commands = []
        self.command_addresses = []
        self.hold_busy = False
        self.cpu.hook_add(UC_HOOK_MEM_WRITE | UC_HOOK_MEM_READ, self.register, begin=FTFC, end=FTFC+3)

    def check_fetch(self, cpu, address, size, user_data):
        self.assertTrue(CODE <= address < self.code_end)
        self.assertLessEqual(address + size, self.code_end)

    def register(self, cpu, access, address, width, value, user_data):
        from unicorn import UC_MEM_READ
        if access == UC_MEM_READ:
            cpu.mem_write(FTFC, struct.pack("<I", self.status))
            return
        if not value & 0x80:
            return
        data = cpu.mem_read(FTFC + 0x1C, 16)
        op = data[0]
        address = int.from_bytes(data[1:5], "little")
        base = address & ~2047
        self.assertIn(base, self.sectors)
        sector = self.sectors[base]
        offset = address - base
        self.commands.append(op)
        self.command_addresses.append(address)
        if self.hold_busy:
            self.status &= ~0x80
            return
        length = (data[5] + 1) * 8
        if op == 5:
            self.assertEqual(offset, 0)
            sector[:] = bytes([255]) * 2048
        elif op == 1:
            if sector[offset:offset + length] != bytes([255]) * length:
                self.status |= 1
        elif op == 6:
            self.assertEqual(length, 256)
            sector[offset:offset + length] = cpu.mem_read(0x14000000 + (address & 0x7FF), length)
        elif op == 2:
            if sector[offset:offset + 8] != data[5:13]:
                self.status |= 1
        else:
            self.fail(f"unexpected FTFC command {op}")

    def call(self, op, addr=0, data=0, returns=True):
        for reg, value in [(UC_ARM_REG_SP, 0x2000E000), (UC_ARM_REG_LR, 0x20009FFF),
                           (UC_ARM_REG_R0, op), (UC_ARM_REG_R1, addr), (UC_ARM_REG_R2, data)]:
            self.cpu.reg_write(reg, value)
        count = 200000 if returns else 2000
        self.cpu.emu_start(CODE + 1, 0x20009FFE, count=count)
        if not returns:
            self.assertLess(self.cpu.reg_read(UC_ARM_REG_PC), self.code_end)
            self.assertGreaterEqual(self.cpu.reg_read(UC_ARM_REG_PC), CODE)
            return None
        self.assertEqual(self.cpu.reg_read(UC_ARM_REG_PC), 0x20009FFE)
        return self.cpu.reg_read(UC_ARM_REG_R0)

    def test_image(self):
        record = SRecordImage.open(folder / "driver.srec")
        self.assertEqual((record.start, record.entry), (CODE, CODE+1))
        image = (folder / "driver.bin").read_bytes()
        self.assertEqual(record.end, CODE + len(image))
        for address, chunk in record.records:
            self.assertEqual(chunk, image[address-CODE:address-CODE+len(chunk)])
        manifest = json.loads((folder / "driver.json").read_text(encoding="ascii"))
        self.assertEqual(manifest, {
            "abi": 2, "base": CODE, "entry": CODE + 1, "buffer": BUFFER, "length": len(image),
            "sha256": hashlib.sha256(image).hexdigest(), "crc32": zlib.crc32(image),
            "execution_authorized": False,
        })
        header = (folder / "flash_driver_trusted.h").read_text(encoding="ascii")
        initializer = header.split("BOOT_FD_SHA256_BYTES", 1)[1]
        digest = bytes(int(value, 16) for value in re.findall(r"0x([0-9A-F]{2})U", initializer))
        self.assertEqual(digest, hashlib.sha256(image).digest())
        self.assertIn(f"#define BOOT_FD_LENGTH ({len(image)}U)", header)
        self.assertEqual(self.call(0), ABI_REPLY)

    def test_elf_rejects_non_closed_image(self):
        binary = (folder / "driver.bin").read_bytes()
        elf = (folder / "driver.axf").read_bytes()
        validate_image(elf, binary)
        program_offset = struct.unpack_from("<I", elf, 28)[0]
        for offset, value, fmt in (
            (18, 62, "<H"), (24, CODE + 3, "<I"), (44, 2, "<H"),
            (program_offset + 20, len(binary) + 4, "<I"), (program_offset + 24, 7, "<I"),
        ):
            with self.subTest(offset=offset):
                modified = bytearray(elf)
                struct.pack_into(fmt, modified, offset, value)
                with self.assertRaises(ValueError):
                    validate_image(modified, binary)
        with self.assertRaises(ValueError):
            validate_image(elf, bytes([binary[0] ^ 1]) + binary[1:])

    def test_range(self):
        for addr in (0, 0xF800, 0xFFFF, 0x10100, COMMIT + 256, 0xF0000,
                     0x100000, 0x10020000, 0xFFFFF800):
            self.assertEqual(self.call(1, addr), 1)
        self.assertEqual(self.call(1, APP_START, BUFFER), 1)
        for op in (2, 3):
            for addr in (0xFF00, APP_START + 1, COMMIT - 1, COMMIT + 256, 0xF0000, 0x10020000):
                self.assertEqual(self.call(op, addr, BUFFER), 1)
            self.assertEqual(self.call(op, APP_START, CODE), 1)
            self.assertEqual(self.call(op, APP_START, 0), 1)
        self.assertEqual(self.call(4, 0x10000, BUFFER), 1)
        self.assertEqual(self.commands, [])

    def test_guards(self):
        for bit in [1, 4, 24, 25, 26, 27, 11]:
            self.status = READY | (1 << bit)
            self.assertEqual(self.call(1, 0x10000), 2)
        self.status = READY
        self.cpu.mem_write(0xE0082000, bytes([1]))
        self.assertEqual(self.call(1, 0x10000), 2)
        self.cpu.mem_write(0xE0082000, bytes([0]))
        self.cpu.mem_write(0x4005F02C, bytes([1]))
        self.assertEqual(self.call(1, 0x10000), 2)
        self.cpu.mem_write(0x4005F02C, bytes([0]))
        self.cpu.reg_write(UC_ARM_REG_PRIMASK, 0)
        self.assertEqual(self.call(1, 0x10000), 2)
        self.assertEqual(self.commands, [])

    def test_program(self):
        self.assertEqual(self.call(1, 0x10000), 0)
        self.assertEqual(self.call(2, 0x10100, BUFFER), 0)
        self.assertEqual(self.commands, [5, 1, 1, 6] + [2]*32)
        self.assertEqual(self.sector[256:512], bytes(range(256)))
        self.assertEqual(self.call(2, 0x10100, BUFFER), 4)
        self.assertEqual(self.commands.count(6), 1)

    def test_last_app_section(self):
        self.assertEqual(self.call(1, APP_LAST_SECTOR), 0)
        last_section = COMMIT - 256
        self.assertEqual(self.call(2, last_section, BUFFER), 0)
        self.assertEqual(self.sectors[APP_LAST_SECTOR][-256:], bytes(range(256)))
        self.assertEqual(self.command_addresses[-1], COMMIT - 8)

    def test_commit_first_section_only(self):
        self.assertEqual(self.call(1, COMMIT), 0)
        record = bytes.fromhex("00A00000AABBCCDD55464D31AAB9B2CE")
        section = record + bytes([255]) * (256 - len(record))
        self.cpu.mem_write(BUFFER, section)
        self.assertEqual(self.call(2, COMMIT, BUFFER), 0)
        self.assertEqual(self.call(3, COMMIT, BUFFER), 0)
        self.assertEqual(self.commands, [5, 1, 1, 6] + [2] * 64)
        self.assertEqual(self.sectors[COMMIT][:256], section)
        self.assertEqual(self.sectors[COMMIT][256:], bytes([255]) * (2048 - 256))
        self.assertNotIn(COMMIT + 256, self.command_addresses)
        self.assertEqual(self.call(2, COMMIT, BUFFER), 4)
        self.assertEqual(self.commands.count(6), 1)

    def test_commit_padding_rejected_without_commands(self):
        for offset in (16, 255):
            self.cpu.mem_write(BUFFER, bytes([255]) * 256)
            self.cpu.mem_write(BUFFER + offset, b"\x00")
            for op in (2, 3):
                self.assertEqual(self.call(op, COMMIT, BUFFER), 1)
        self.assertEqual(self.commands, [])

    def test_busy_does_not_return_to_flash(self):
        self.hold_busy = True
        self.call(1, APP_START, returns=False)
        self.assertEqual(self.commands, [5])
        self.assertEqual(self.cpu.reg_read(UC_ARM_REG_PRIMASK), 1)

    def test_verify_failure(self):
        self.assertEqual(self.call(3, 0x10000, BUFFER), 6)
        self.assertEqual(self.commands, [2])


if __name__ == "__main__":
    folder = Path(sys.argv.pop(1))
    unittest.main()
