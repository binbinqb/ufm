"""CVM0146 EVB APP image validation; author: binbina."""

from dataclasses import dataclass
from pathlib import Path
import struct
import zlib

from srecord_image import SRecordImage

APP_START = 0x10000
APP_LIMIT = 0xEF800
CAPACITY = APP_LIMIT - APP_START
STACK_TOP = 0x2000F000
CODE_START = 0x10400
MAX_FILE = 16 * 1024 * 1024


@dataclass(frozen=True, slots=True)
class FirmwareImage:
    data: bytes

    def __post_init__(self) -> None:
        if len(self.data) % 8:
            raise ValueError("APP 长度必须 8 字节对齐")
        self._entry(self.data)

    @property
    def crc(self) -> int:
        return zlib.crc32(self.data)

    @staticmethod
    def _entry(data: bytes | bytearray) -> int:
        if len(data) < 16 or len(data) > CAPACITY:
            raise ValueError("APP 镜像容量非法")
        msp, vector = struct.unpack_from("<II", data)
        entry = vector & ~1
        if msp != STACK_TOP or not vector & 1 or entry < CODE_START:
            raise ValueError("APP 链接向量非法（MSP、Thumb、入口）")
        offset = entry - APP_START
        if offset + 2 > len(data) or data[offset:offset + 2] == b"\xff\xff":
            raise ValueError("Reset_Handler 入口无实际指令")
        return offset

    @classmethod
    def from_binary(cls, data: bytes) -> "FirmwareImage":
        cls._entry(data)  # Validate against the unpadded original length.
        return cls(data + b"\xff" * (-len(data) % 8))

    @classmethod
    def from_hex(cls, text: str) -> "FirmwareImage":
        data = bytearray(b"\xff" * CAPACITY)
        written = bytearray(CAPACITY)
        base = high = 0
        eof = False
        for line_no, line in enumerate(text.splitlines(), 1):
            line = line.strip()
            if not line:
                continue
            if eof:
                raise ValueError(f"HEX 第 {line_no} 行：EOF 后还有记录")
            if not line.startswith(":") or not 11 <= len(line) <= 521 or len(line) % 2 != 1:
                raise ValueError(f"HEX 第 {line_no} 行：格式错误")
            if any(c not in "0123456789abcdefABCDEF" for c in line[1:]):
                raise ValueError(f"HEX 第 {line_no} 行：非法字符")
            raw = bytes.fromhex(line[1:])
            count, address, kind = struct.unpack_from(">BHB", raw)
            if len(raw) != count + 5 or sum(raw) & 0xff:
                raise ValueError(f"HEX 第 {line_no} 行：长度或校验和错误")
            content = raw[4:-1]
            if kind == 0:
                first = base + address
                if count == 0 or address + count > 0x10000 or first < APP_START or first + count > APP_LIMIT:
                    raise ValueError(f"HEX 第 {line_no} 行：APP 越界")
                offset = first - APP_START
                end = offset + count
                if any(written[offset:end]):
                    raise ValueError(f"HEX 第 {line_no} 行：地址重叠")
                data[offset:end] = content
                written[offset:end] = b"\x01" * count
                high = max(high, end)
            elif kind in (1, 2, 3, 4, 5):
                sizes = {1: 0, 2: 2, 3: 4, 4: 2, 5: 4}
                if address or count != sizes[kind]:
                    raise ValueError(f"HEX 第 {line_no} 行：控制记录非法")
                if kind == 1:
                    eof = True
                elif kind == 2:
                    base = int.from_bytes(content, "big") << 4
                elif kind == 4:
                    base = int.from_bytes(content, "big") << 16
            else:
                raise ValueError(f"HEX 第 {line_no} 行：未知记录")
        if not eof or not all(written[:8]):
            raise ValueError("HEX 缺少 EOF 或完整向量")
        entry = cls._entry(data[:high])
        if not all(written[entry:entry + 2]):
            raise ValueError("HEX 的 Reset_Handler 指向未提供的空洞")
        return cls(bytes(data[:high + (-high % 8)]))

    @classmethod
    def from_srecord(cls, srec: SRecordImage) -> "FirmwareImage":
        if srec.start < APP_START or srec.end > APP_LIMIT:
            raise ValueError("SREC 数据超出 APP 区")
        data = bytearray(b"\xff" * (srec.end - APP_START))
        written = bytearray(len(data))
        for address, payload in srec.records:
            offset = address - APP_START
            data[offset:offset + len(payload)] = payload
            written[offset:offset + len(payload)] = b"\x01" * len(payload)
        if not all(written[:8]):
            raise ValueError("SREC 缺少完整 APP 向量")
        entry = cls._entry(data)
        if not all(written[entry:entry + 2]):
            raise ValueError("SREC 的 Reset_Handler 指向未提供的空洞")
        # The termination address is only metadata, not used to launch code.
        if srec.entry:
            offset = (srec.entry & ~1) - APP_START
            if not 0 <= offset < len(written) or not written[offset]:
                raise ValueError("SREC 终止入口不在实际 APP 数据区")
        return cls.from_binary(bytes(data))

    @classmethod
    def open(cls, path: str | Path) -> "FirmwareImage":
        path = Path(path)
        with path.open("rb") as stream:
            data = stream.read(MAX_FILE + 1)
        if len(data) > MAX_FILE:
            raise ValueError("APP 文件超过 16 MiB")
        if path.suffix.lower() in (".srec", ".s19", ".s28", ".s37", ".mot", ".srec32"):
            return cls.from_srecord(SRecordImage.parse(data.decode("ascii")))
        if path.suffix.lower() == ".bin":
            return cls.from_binary(data)
        if path.suffix.lower() == ".hex":
            return cls.from_hex(data.decode("ascii"))
        raise ValueError("仅支持 APP SREC/HEX/BIN")
