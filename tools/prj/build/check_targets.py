"""Verify the linked slots and inspect the engineering SRAM command path; never use hardware."""
import re
import struct
import subprocess
from pathlib import Path

RAM_LOW, RAM_TOP = 0x1FFF0800, 0x20000000
APP_BASE, META_BASE = 0x10000, 0xEF800

APP_REQUIRED = ("Uds_Run", "Uds_Init", "UdsService22_ReadDataByIdentifier",
                "UdsService10_DeferredProgramming")
APP_FORBIDDEN = ("FlashDrv_ProgramPhrase", "FlashDrv_ProgramSection", "FlashDrv_EraseSector", "ram_command",
                 "boot_protocol_request", "boot_protocol_poll", "boot_protocol_download",
                 "boot_protocol_transfer", "boot_protocol_finish",
                 "UdsService34_RequestDownload", "UdsService36_TransferData")
BOOT_REQUIRED = ("Uds_Run", "Uds_Init", "Uds_JobBegin",
                 "UdsService10_ParseProgramming", "UdsService10_ProgrammingReply",
                 "UdsService11_ParseHardReset", "UdsService11_HardResetReply",
                 "UdsService22_ReadSingleDid", "UdsService22_ReadDataByIdentifier",
                 "UdsService34_ParseFixedDownload", "UdsService34_DownloadReply",
                 "UdsService36_ParseBlock", "UdsService36_BlockReply",
                 "UdsService37_ParseCrc", "UdsService37_ExitReply",
                 "boot_protocol_download", "boot_protocol_transfer", "boot_protocol_finish",
                 "boot_protocol_poll", "FlashDrv_ProgramSection", "FlashDrv_EraseSector", "boot_target_jump")
BOOT_FORBIDDEN = ("boot_protocol_request", "FlashDrv_ProgramPhrase",
                  "UdsService10_SessionControl", "UdsService11_ResetEcu",
                  "UdsService34_RequestDownload", "UdsService36_TransferData",
                  "UdsService37_RequestTransferExit")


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


def check_ram(map_text, dis, writable=True):
    m = re.search(r'Execution Region RW_m_code \(Exec base: (0x\w+), Load base: (0x\w+), Size: (0x\w+)', map_text)
    require(m, "missing RAM code")
    ram, load, size = [int(s, 16) for s in m.groups()]
    require(RAM_LOW <= ram and ram+size <= RAM_TOP and load+size <= APP_BASE, "RAM code load/execute bounds")
    required = ["flash_busy_trap", "ftfc_command", "FlashDrv_CommandSequence", "FlashDrv_CheckPhrase",
                "FlashDrv_Read1sSection", "observe_begin", "command_ready", "observe_result"]
    if writable:
        required.extend(["FlashDrv_ProgramSection", "FlashDrv_EraseSector", "FlashDrv_SetFlexRam"])
    for name in required:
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
    require(name in ("bootloader", "app"), "unknown target")
    start, end = (0, APP_BASE)
    if name == "app":
        start, end = APP_BASE, META_BASE
    image, count, pc, raw_size = _payload(prefix.with_suffix(".hex"), start, end)
    map_text = prefix.with_suffix(".map").read_text(errors="replace")
    mailbox = re.search(r"Execution Region BOOT_HANDOFF .*?Exec base: (0x\w+), .*?Size: (0x\w+)", map_text)
    require(mailbox and int(mailbox[1], 16) == 0x1FFF03F8 and int(mailbox[2], 16) == 8,
            "invalid Boot/APP handoff reservation")
    expected = re.search(r"Load Region LR_SLOT \(Base: (0x\w+), Size: (0x\w+), Max: (0x\w+)", map_text)
    require(expected and int(expected[1],16)==start and int(expected[3],16)==end-start, "wrong MAP slot")
    # AC6 LR_SLOT size is the raw load extent before host phrase padding.
    load_size = int(expected[2], 16)
    require(0 < load_size <= end - start, "MAP overflow")
    require(load_size == raw_size and (load_size + 7) & ~7 == len(image), "MAP/HEX load extent mismatch")
    require(re.search(r"\.uvprojx|Execution Region VECTOR_ROM", map_text), "missing vectors")
    required, forbidden = APP_REQUIRED, APP_FORBIDDEN
    if name == "bootloader":
        required, forbidden = BOOT_REQUIRED, BOOT_FORBIDDEN
    for symbol in forbidden:
        require(not re.search(r"^\s+" + symbol + r"\s+0x\w+\s+Thumb Code", map_text, re.M),
                "unexpected role symbol: " + symbol)
    for symbol in required:
        require(re.search(r"^\s+" + symbol + r"\s+0x\w+\s+Thumb Code", map_text, re.M),
                "missing role symbol: " + symbol)
    if name == "bootloader":
        require(fromelf is not None, "Boot RAM proof needs fromelf")
        dis = subprocess.check_output([str(fromelf), "--text", "-c", str(prefix.with_suffix(".axf"))])
        print(check_ram(map_text, dis.decode(errors="replace"), True))
    return image, count, pc


def check_layout(text, target):
    """Check the linked image, independently of the input scatter template."""
    regions = {}
    for name, address, size, limit in re.findall(
            r"Execution Region (\w+) \(Exec base: (0x\w+), Load base: 0x\w+, Size: (0x\w+), Max: (0x\w+)", text):
        require(name not in regions, "duplicate execution region " + name)
        regions[name] = (int(address, 16), int(size, 16), int(limit, 16))
    base = APP_BASE if target == "app" else 0
    for name, addr, length in (("VECTOR_ROM", base, 1024), ("VECTOR_RAM", 0x1fff0400, 1024),
                               ("BOOT_HANDOFF", 0x1fff03f8, 8)):
        require(regions.get(name) == (addr, length, length), "layout mismatch: " + name)
    custom, used, limit = regions["RW_m_custom_section"]
    require(custom == 0x1fff0000 and used <= limit == 0x3f8, "custom RAM overlaps handoff")
    rw, data, _ = regions["RW_m_data"]
    code, size, _ = regions["RW_m_code"]
    require(rw == RAM_LOW and rw + data <= code and code + size <= RAM_TOP, "lower RAM bounds")
    if target == "bootloader":
        require(regions.get("BOOT_RAM_END", (None,))[0] == code + size, "RAM end mismatch")
    zi, used, limit = regions["RW_m_data_2"]
    heap, length, _ = regions["ARM_LIB_HEAP"]
    sp, stack, _ = regions["ARM_LIB_STACK"]
    require(zi == RAM_TOP and used <= limit and zi + limit == heap and heap + length == sp
            and sp + stack == 0x2000f000, "upper RAM bounds")
    return list(regions["BOOT_HANDOFF"][:2])
