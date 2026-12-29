"""Verify the linked slots and inspect the engineering SRAM command path; never use hardware."""
import argparse
import hashlib
import re
import struct
import subprocess
from pathlib import Path

BASE = Path(__file__).resolve().parent
APP = BASE.parent / "app"
RAM_LOW, RAM_TOP = 0x1FFF0800, 0x20000000
APP_BASE, META_BASE = 0x10000, 0xEF800


def require(condition, message):
    if not condition:
        raise ValueError(message)


def _payload(path, start, limit):
    """Read a checksummed Intel HEX. Reject overlaps, after-EOF records and any out-of-slot data."""
    data = {}
    base = 0
    eof = False
    for line in path.read_text(encoding="ascii").splitlines():
        require(not eof and line.startswith(":"), f"bad line or trailing record in {path}")
        record = bytes.fromhex(line[1:])
        require(len(record) >= 5 and record[0] + 5 == len(record) and sum(record) % 256 == 0,
                f"HEX length/checksum: {line}")
        count, low, kind = record[0], int.from_bytes(record[1:3], "big"), record[3]
        raw = record[4:-1]
        if kind == 0:
            for offset, value in enumerate(raw):
                address = base + low + offset
                require(start <= address < limit and address not in data, f"overlap/overflow @{address:#x}")
                data[address] = value
        elif kind == 1:
            require(count == 0 and low == 0, "bad EOF")
            eof = True
        elif kind in (2, 4):
            require(count == 2 and low == 0, "bad base")
            shift = 4 if kind == 2 else 16
            base = int.from_bytes(raw, "big") << shift
        elif kind in (3, 5):
            require(count == 4 and low == 0, "bad entry record")
        else:
            raise ValueError(f"unsupported HEX type {kind}")
    require(eof and data and min(data) == start, "missing vectors or EOF")
    require(all(start+i in data for i in range(8)), "incomplete vectors")
    last = max(data) + 1
    size = (last-start+7) & ~7
    require(start+size <= limit, "phrase padding would escape slot")
    image = bytearray(b"\xff"*size)
    for addr, value in data.items():
        image[addr-start] = value
    sp, pc = struct.unpack_from("<II", image)
    require(sp == 0x2000F000 and pc & 1 and start+0x400 <= pc-1 < last, "invalid reset vectors")
    entry = pc & ~1
    require(entry in data and entry + 1 in data and image[entry-start:entry-start+2] != b"\xff\xff",
            "reset handler missing or erased")
    return bytes(image), len(data), pc, last - start


def payload(path, start, limit):
    """Read a slot and return the normalized image, addressed count, and PC."""
    return _payload(path, start, limit)[:3]


def check_ram(map_text, dis):
    m = re.search(r'Execution Region RW_m_code \(Exec base: (0x\w+), Load base: (0x\w+), Size: (0x\w+)', map_text)
    require(m, "missing RAM code")
    ram, load, size = [int(s, 16) for s in m.groups()]
    require(RAM_LOW <= ram and ram+size <= RAM_TOP and load+size <= APP_BASE, "RAM code load/execute bounds")
    for name in ("flash_busy_trap", "ram_command", "FlashDrv_ProgramPhrase", "FlashDrv_EraseSector",
                 "FlashDrv_CommandSequence", "FlashDrv_CheckPhrase", "FlashDrv_Read1sSection"):
        s = re.search(r"^\s+"+name+r"\s+(0x\w+)\s+Thumb Code", map_text, re.M)
        require(s and ram <= (int(s[1], 16) & ~1) < ram+size, f"not in RAM: {name}")
    branches = 0
    bytes_seen = 0
    for row in dis.splitlines():
        address = re.match(r"^\s*0x([0-9a-fA-F]+):", row)
        if not address or not ram <= int(address[1],16) < ram+size:
            continue
        dec = re.match(r"^\s*0x\w+:\s+([0-9a-fA-F]{4,8})\s+.{2,4}?\s{2,}(\S+)\s*(.*)$", row)
        require(dec, "unparsed RAM instruction: "+row)
        encoding, op, args = dec.groups()
        bytes_seen += len(encoding)//2
        mnemonic = op.split(".")[0]
        if mnemonic.startswith("BX"):
            require(args.strip() == "lr", "unchecked computed branch")
        if mnemonic.startswith("LDR") and "pc" in args.lower():
            raise ValueError("inspect PC-relative load: "+row)
        if mnemonic.startswith("DC") or mnemonic in ("BLX", "TBB", "TBH"):
            raise ValueError("inspect RAM data/indirect branch: "+row)
        if re.fullmatch(r"B(L|EQ|NE|CS|CC|HS|LO|MI|PL|VS|VC|HI|LS|GE|LT|GT|LE)?|CBNZ|CBZ", mnemonic):
            found = re.findall(r"0x[0-9a-fA-F]+", args)
            require(any(ram <= int(v,16) < ram+size for v in found), "outgoing RAM branch: "+row)
            branches += 1
    require(bytes_seen == size and branches > 0, "incomplete disassembly coverage")
    return f"RAM exec=[{ram:#x},{ram+size:#x}) load={load:#x}; {branches} bounded branches/{bytes_seen} bytes"


def verify_target(name, prefix, fromelf=None):
    """Validate exactly one known target at its fixed link bounds."""
    require(name in ("bootloader", "boot_bench", "app"), "unknown target")
    start, end = (0, APP_BASE)
    if name == "app":
        start, end = APP_BASE, META_BASE
    image, count, pc, raw_size = _payload(prefix.with_suffix(".hex"), start, end)
    map_text = prefix.with_suffix(".map").read_text(errors="replace")
    expected = re.search(r"Load Region LR_SLOT \(Base: (0x\w+), Size: (0x\w+), Max: (0x\w+)", map_text)
    require(expected and int(expected[1],16)==start and int(expected[3],16)==end-start, "wrong MAP slot")
    # AC6 LR_SLOT size is the raw load extent before host phrase padding.
    load_size = int(expected[2], 16)
    require(0 < load_size <= end - start, "MAP overflow")
    require(load_size == raw_size and (load_size + 7) & ~7 == len(image), "MAP/HEX load extent mismatch")
    require(re.search(r"\.uvprojx|Execution Region VECTOR_ROM", map_text), "missing vectors")
    if name != "boot_bench":
        for sym in ("FlashDrv_ProgramPhrase", "FlashDrv_EraseSector", "ram_command",
                    "boot_protocol_request", "boot_protocol_poll",
                    "UdsService34_RequestDownload", "UdsService36_TransferData"):
            require(not re.search(r"^\s+"+sym+r"\s+0x\w+\s+Thumb Code", map_text, re.M),
                    f"unexpected programming path in read-only {name}: {sym}")
        for sym in ("Uds_Run", "Uds_Init", "UdsService22_ReadDataByIdentifier"):
            require(re.search(r"^\s+"+sym+r"\s+0x\w+\s+Thumb Code", map_text, re.M),
                    f"shared UDS path missing from {name}: {sym}")
    if name == "boot_bench":
        require(not re.search(r"^\s+Uds_Run\s+0x\w+\s+Thumb Code", map_text, re.M),
                "engineering image must not contain a second dispatcher")
        require(fromelf is not None, "engineering RAM proof needs fromelf")
        dis = subprocess.check_output([str(fromelf), "--text", "-c", str(prefix.with_suffix(".axf"))])
        print(check_ram(map_text, dis.decode(errors="replace")))
    return image, count, pc


def verify(fromelf, outdir):
    outdir.mkdir(parents=True, exist_ok=True)
    for name, root in (("bootloader", BASE), ("boot_bench", BASE), ("app", APP)):
        prefix = root / "obj" / name / name
        image, count, pc = verify_target(name, prefix, fromelf)
        if name == "app":
            (outdir / "app.bin").write_bytes(image)
        print(f"{name}: {count} addressed bytes, packed={len(image)}, PC={pc:#x}, sha256={hashlib.sha256(image).hexdigest()}")

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--fromelf", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True, help="New/isolated artifact directory")
    args = p.parse_args()
    verify(args.fromelf, args.out)
