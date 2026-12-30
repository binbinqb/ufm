"""执行 AC6 生成的 Thumb 代码。仅在本进程建模 FTFC，禁止连接目标。"""
from pathlib import Path
import sys
import struct
import unittest

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                              UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_PRIMASK)

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from srecord_image import SRecordImage

FTFC = 0x40020000
CODE = 0x20008000
BUFFER = 0x2000A000
READY = 0x101280


class DriverTest(unittest.TestCase):
    def setUp(self):
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        for base, size in [(CODE, 0x2000), (BUFFER, 4096), (0x2000D000, 4096),
                           (0x1FFF0000, 4096), (0xE000E000, 4096), (0xE0082000, 4096),
                           (0x4005F000, 4096), (FTFC, 4096), (0x14000000, 4096)]:
            self.cpu.mem_map(base, size)
        self.cpu.mem_write(CODE, (folder / "driver.bin").read_bytes())
        self.cpu.mem_write(0xE000ED08, struct.pack("<I", 0x1FFF0400))
        self.cpu.mem_write(0x1FFF0408, struct.pack("<II", 0x1FFF0801, 0x1FFF0801))
        self.cpu.mem_write(BUFFER, bytes(range(256)))
        self.cpu.reg_write(UC_ARM_REG_PRIMASK, 1)
        self.status = READY
        self.sector = bytearray(2048)
        self.commands = []
        self.cpu.hook_add(UC_HOOK_MEM_WRITE | UC_HOOK_MEM_READ, self.register, begin=FTFC, end=FTFC+3)

    def register(self, cpu, access, address, width, value, user_data):
        from unicorn import UC_MEM_READ
        if access == UC_MEM_READ:
            cpu.mem_write(FTFC, struct.pack("<I", self.status))
            return
        if not value & 0x80:
            return
        data = cpu.mem_read(FTFC + 0x1C, 16)
        op = data[0]
        offset = int.from_bytes(data[1:5], "little") - 0x10000
        self.assertTrue(0 <= offset < 2048)
        self.commands.append(op)
        length = (data[5] + 1) * 8
        if op == 5:
            self.assertEqual(offset, 0)
            self.sector[:] = bytes([255]) * 2048
        elif op == 1:
            if self.sector[offset:offset + length] != bytes([255]) * length:
                self.status |= 1
        elif op == 6:
            self.assertEqual(length, 256)
            self.sector[offset:offset+length] = cpu.mem_read(0x14000000 + offset, length)
        elif op == 2:
            if self.sector[offset:offset+8] != data[5:13]:
                self.status |= 1
        else:
            self.fail(f"unexpected FTFC command {op}")

    def call(self, op, addr=0, data=0):
        for reg, value in [(UC_ARM_REG_SP, 0x2000E000), (UC_ARM_REG_LR, 0x20009FFF),
                           (UC_ARM_REG_R0, op), (UC_ARM_REG_R1, addr), (UC_ARM_REG_R2, data)]:
            self.cpu.reg_write(reg, value)
        self.cpu.emu_start(CODE + 1, 0x20009FFE, count=200000)
        self.assertEqual(self.cpu.reg_read(UC_ARM_REG_PC), 0x20009FFE)
        return self.cpu.reg_read(UC_ARM_REG_R0)

    def test_image(self):
        record = SRecordImage.open(folder / "driver.srec")
        self.assertEqual((record.start, record.entry), (CODE, CODE+1))
        image = (folder / "driver.bin").read_bytes()
        self.assertEqual(record.end, CODE + len(image))
        for address, chunk in record.records:
            self.assertEqual(chunk, image[address-CODE:address-CODE+len(chunk)])
        self.assertEqual(self.call(0), 0x46440100)

    def test_range(self):
        for addr in (0, 0xFFFF, 0x10100, 0xEF800, 0x100000, 0x10020000, 0xFFFFF800):
            self.assertEqual(self.call(1, addr), 1)
        self.assertEqual(self.call(2, 0x10001, BUFFER), 1)
        self.assertEqual(self.call(2, 0x10000, CODE), 1)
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

    def test_verify_failure(self):
        self.assertEqual(self.call(3, 0x10000, BUFFER), 6)
        self.assertEqual(self.commands, [2])


if __name__ == "__main__":
    folder = Path(sys.argv.pop(1))
    unittest.main()
