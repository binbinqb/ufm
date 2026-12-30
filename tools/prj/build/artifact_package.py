"""Deterministic APP/Boot manufacturing build evidence, never an update authorization.

Keil HEX+MAP+AXF -> slot/role check -> canonical BIN+SREC -> manifest -> readback.
The engineering FlashDriver is not a supported artifact here. No target is opened.
"""
from pathlib import Path
import hashlib
import json
import re
import struct
import zlib
import subprocess
import tempfile

from check_targets import (APP_BASE, META_BASE, APP_REQUIRED, APP_FORBIDDEN,
                           BOOT_REQUIRED, BOOT_FORBIDDEN, require, verify_target)
from version_artifact import verify_record

SCHEMA = "ufm-image-artifact-v1"
PLATFORM = "CVM0146-evb"
LAYOUT = "cvm0146-single-slot-v1"
ROLES = {"app": ("app", APP_BASE, META_BASE),
         "boot-engineering": ("bootloader", 0, APP_BASE)}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def file_digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def record(kind, address, data=b""):
    n = 2 if kind == "0" else 4
    body = address.to_bytes(n, "big") + data
    body = bytes([len(body) + 1]) + body
    return "S" + kind + (body + bytes([(~sum(body)) & 0xff])).hex().upper()


def encode_srec(data, base, entry, role):
    """Canonical S0/S3/S7, 32-byte chunks, uppercase ASCII and LF."""
    tag = b"UFMAPP" if role == "app" else b"UFMBOOT"
    lines = [record("0", 0, tag)]
    for offset in range(0, len(data), 32):
        lines.append(record("3", base + offset, data[offset:offset + 32]))
    lines.append(record("7", entry))
    return ("\n".join(lines) + "\n").encode("ascii")


def decode_srec(text, base, end, role):
    """Independently parse the emitted canonical SREC and reject discontinuities."""
    limit = end - base
    require(len(text) <= limit * 4 + 128, "SREC too large")
    records = text.decode("ascii").splitlines()
    require(len(records) >= 3, "incomplete SREC")
    result = bytearray()
    reset = None
    for pos, line in enumerate(records):
        require(line.startswith("S") and len(line) >= 8, "malformed SREC")
        kind = line[1]
        require(kind in ("0", "3", "7"), "unsupported SREC record")
        require(re.fullmatch("[0-9A-F]+", line[2:]) is not None, "noncanonical SREC")
        raw = bytes.fromhex(line[2:])
        require(len(raw) == raw[0] + 1 and sum(raw) & 0xff == 0xff, "bad SREC checksum/count")
        n = 2 if kind == "0" else 4
        require(len(raw) >= n + 2, "short SREC record")
        address = int.from_bytes(raw[1:1 + n], "big")
        data = raw[1 + n:-1]
        if pos == 0:
            tag = b"UFMAPP" if role == "app" else b"UFMBOOT"
            require(kind == "0" and address == 0 and data == tag, "wrong SREC role header")
        elif pos == len(records) - 1:
            require(kind == "7" and not data, "missing SREC termination")
            reset = address
        else:
            require(kind == "3" and address == base + len(result), "SREC overlap/gap")
            require(0 < len(data) <= 32 and len(result) + len(data) <= limit, "SREC bounds")
            result.extend(data)
    require(reset is not None and result, "missing SREC data")
    sp, pc = struct.unpack_from("<II", result)
    off = (pc & ~1) - base
    require(sp == 0x2000F000 and pc == reset and pc & 1 and off >= 0x400,
            "bad SREC vectors")
    require(off + 2 <= len(result) and result[off:off+2] != b"\xff\xff",
            "bad SREC reset handler")
    require(len(result) % 8 == 0, "SREC phrase alignment")
    require(text == encode_srec(result, base, reset, role), "noncanonical SREC encoding")
    return bytes(result)


def strict_object(pairs):
    out = {}
    for key, value in pairs:
        require(key not in out, "duplicate manifest key")
        out[key] = value
    return out


def keys(value, expected):
    require(type(value) is dict and set(value) == set(expected), "unexpected manifest fields")


def verify_manifest(path, expected_role):
    """Check an offline package by content. This does not authenticate its producer."""
    require(expected_role in ROLES, "unsupported artifact role")
    doc = json.loads(path.read_text(encoding="utf8"), object_pairs_hook=strict_object)
    keys(doc, ("schema", "platform", "layout", "role", "target",
               "execution_authorized", "source", "inputs", "payload", "files"))
    keys(doc["source"], ("commit", "snapshot_sha256", "version_header_sha256", "dirty"))
    keys(doc["inputs"], ("hex_sha256", "map_sha256", "axf_sha256"))
    keys(doc["payload"], ("byte_length", "sha256", "crc32"))
    keys(doc["files"], ("bin", "srec"))
    require(doc["schema"] == SCHEMA and doc["platform"] == PLATFORM and doc["layout"] == LAYOUT,
            "wrong artifact schema/platform/layout")
    require(doc["role"] == expected_role and doc["execution_authorized"] is False,
            "wrong artifact role or unauthorized claim")
    target, base, end = ROLES[expected_role]
    require(doc["target"] == target, "wrong build target")
    source = doc["source"]
    require(re.fullmatch("[0-9a-f]{40}", source["commit"]) is not None, "invalid source commit")
    require(type(source["dirty"]) is bool, "invalid source dirty marker")
    for value in [source["snapshot_sha256"], source["version_header_sha256"],
                  doc["inputs"]["hex_sha256"], doc["inputs"]["map_sha256"],
                  doc["inputs"]["axf_sha256"]]:
        require(re.fullmatch("[0-9a-f]{64}", value) is not None, "invalid source/inputs digest")
    data = None
    for key in ("bin", "srec"):
        info = doc["files"][key]
        keys(info, ("name", "sha256"))
        name = f"{target}.{key}"
        require(info["name"] == name, "unexpected artifact filename")
        body = (path.parent / name).read_bytes()
        require(digest(body) == info["sha256"], "artifact file hash mismatch")
        if key == "bin":
            data = body
        else:
            require(decode_srec(body, base, end, expected_role) == data, "BIN/SREC mismatch")
    payload = doc["payload"]
    require(type(payload["byte_length"]) is int and payload["byte_length"] == len(data),
            "payload size mismatch")
    require(payload["sha256"] == digest(data), "payload SHA mismatch")
    require(payload["crc32"] == f"{zlib.crc32(data):08x}", "payload CRC mismatch")
    return doc


def prove_axf(prefix, fromelf, target="app"):
    """The selected AC6 tool must regenerate the exact HEX and confirm role symbols."""
    require(Path(fromelf).is_file(), "missing fromelf")
    with tempfile.TemporaryDirectory(dir=prefix.parent) as scratch:
        reexport = Path(scratch) / "image.hex"
        subprocess.run([str(fromelf), "--i32combined", "--output", str(reexport),
                        str(prefix.with_suffix(".axf"))], check=True)
        require(reexport.read_bytes() == prefix.with_suffix(".hex").read_bytes(),
                "AXF/HEX mismatch")
    symbols = subprocess.check_output([str(fromelf), "--text", "-s",
                                       str(prefix.with_suffix(".axf"))], text=True)
    map_text = prefix.with_suffix(".map").read_text(errors="replace")
    required, forbidden = APP_REQUIRED, APP_FORBIDDEN
    if target == "bootloader":
        required, forbidden = BOOT_REQUIRED, BOOT_FORBIDDEN
    for name in forbidden:
        require(re.search(r"\b" + name + r"\s+0x[0-9a-f]+", symbols, re.I) is None,
                "unexpected AXF programming symbol: " + name)
    for name in required:
        m = re.search(r"^\s+" + name + r"\s+(0x\w+)\s+Thumb Code", map_text, re.M)
        a = re.search(r"\b" + name + r"\s+(0x[0-9a-f]+)", symbols, re.I)
        require(m and a and int(m[1],16) == int(a[1],16), "MAP/AXF symbol mismatch: " + name)


def package(prefix, out, target, source, fromelf, expected_version=None, modern=False):
    """Generate one deterministic candidate; publish manifest only after checks pass."""
    roles = {v[0]: k for k, v in ROLES.items()}
    require(target in roles, "only APP and engineering Boot produce build images here")
    role = roles[target]
    _, base, _ = ROLES[role]
    out.mkdir(parents=True, exist_ok=True)
    manifest = out / ("manifest.json" if modern or target == "app" else "boot-verification.json")
    # Old data files can remain for diagnostics. Without this marker there is no
    # current verified candidate, even if compilation or conversion failed.
    manifest.unlink(missing_ok=True)
    inputs = {ext: file_digest(prefix.with_suffix("." + ext)) for ext in ("hex", "map", "axf")}
    image, _, pc = verify_target(target, prefix, fromelf)
    prove_axf(prefix, fromelf, target)
    if expected_version is not None:
        verify_record(prefix, target, expected_version)
    srec = encode_srec(image, base, pc, role)
    require(decode_srec(srec, base, ROLES[role][2], role) == image, "SREC round-trip mismatch")
    doc = {
        "schema": SCHEMA, "platform": PLATFORM, "layout": LAYOUT,
        "role": role, "target": target, "execution_authorized": False,
        "source": source, "inputs": {k + "_sha256": v for k, v in inputs.items()},
        "payload": {"byte_length": len(image), "sha256": digest(image),
                    "crc32": f"{zlib.crc32(image):08x}"},
        "files": {}
    }
    # Role filenames are the existing release-loader contract, not the
    # user-chosen Keil product name. Raw AXF/HEX/MAP use the real prefix.
    for ext, data in (("bin", image), ("srec", srec)):
        name = f"{target}.{ext}"
        tmp = out / (name + ".tmp")
        tmp.write_bytes(data)
        tmp.replace(out / name)
        doc["files"][ext] = {"name": name, "sha256": digest(data)}
    for ext, old in inputs.items():
        require(file_digest(prefix.with_suffix("." + ext)) == old, "input changed during packaging")
    candidate = out / ".manifest.tmp"
    candidate.write_text(json.dumps(doc, sort_keys=True, indent=2) + "\n",
                         encoding="utf8", newline="\n")
    verify_manifest(candidate, role)
    candidate.replace(manifest)
    return doc
