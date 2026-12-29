"""Strict Motorola S-record reader; records are data, never executable. Author: binbina."""

from dataclasses import dataclass
from pathlib import Path

MAX_FILE = 16 * 1024 * 1024
ADDRESS_BYTES = {"0": 2, "1": 2, "2": 3, "3": 4, "5": 2, "6": 3, "7": 4, "8": 3, "9": 2}


@dataclass(frozen=True, slots=True)
class SRecordImage:
    records: tuple[tuple[int, bytes], ...]
    entry: int

    @property
    def size(self) -> int:
        return sum(len(data) for _, data in self.records)

    @property
    def start(self) -> int:
        return self.records[0][0]

    @property
    def end(self) -> int:
        address, data = self.records[-1]
        return address + len(data)

    @classmethod
    def open(cls, path: str | Path) -> "SRecordImage":
        with Path(path).open("rb") as stream:
            raw = stream.read(MAX_FILE + 1)
        if len(raw) > MAX_FILE:
            raise ValueError("SREC 文件超过 16 MiB")
        return cls.parse(raw.decode("ascii"))

    @classmethod
    def parse(cls, text: str) -> "SRecordImage":
        records: list[tuple[int, bytes]] = []
        width = None
        header = counted = terminated = False
        entry = 0
        for line_number, line in enumerate(text.splitlines(), 1):
            line = line.strip()
            if not line:
                continue
            def require(condition: bool, detail: str) -> None:
                if not condition:
                    raise ValueError(f"SREC 第 {line_number} 行：{detail}")

            require(not terminated, "终止记录后还有记录")
            require(len(line) >= 10 and len(line) <= 514 and len(line) % 2 == 0 and
                    line[0] == "S" and line[1] in ADDRESS_BYTES, "记录格式/类型错误")
            require(all(c in "0123456789abcdefABCDEF" for c in line[2:]), "非法十六进制字符")
            raw = bytes.fromhex(line[2:])
            kind = line[1]
            address_bytes = ADDRESS_BYTES[kind]
            count = raw[0]
            require(count == len(raw) - 1 and count >= address_bytes + 1 and sum(raw) & 0xff == 0xff,
                    "长度或校验和错误")
            address = int.from_bytes(raw[1:1 + address_bytes], "big")
            data = raw[1 + address_bytes:-1]
            if kind == "0":
                require(not header and not records and not counted and address == 0, "S0 位置/地址非法")
                header = True
            elif kind in ("1", "2", "3"):
                require(not counted and bool(data), "空数据或计数记录后有数据")
                require(width is None or width == address_bytes, "不允许混合数据地址宽度")
                require(address + len(data) <= 1 << (8 * address_bytes), "地址溢出")
                width = address_bytes
                records.append((address, data))
            elif kind in ("5", "6"):
                require(bool(records) and not counted and not data and address == len(records), "数据记录计数错误")
                counted = True
            else:
                require(bool(records) and not data and address_bytes == width, "终止记录与数据地址宽度不匹配")
                entry = address
                terminated = True
        if not terminated or not records:
            raise ValueError("SREC 缺少数据或终止记录")
        records.sort(key=lambda item: item[0])
        for (address, data), (next_address, _) in zip(records, records[1:]):
            if address + len(data) > next_address:
                raise ValueError("SREC 数据地址重叠")
        return cls(tuple(records), entry)
