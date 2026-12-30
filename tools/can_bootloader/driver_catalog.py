"""Validate the bundled CVM0146 ABI2 Driver release. Author: binbina."""

from dataclasses import dataclass
from hashlib import sha256
import json
from pathlib import Path
import re
import zlib

from srecord_image import SRecordImage

DRIVER_BASE = 0x20008000
DRIVER_CAPACITY = 0x2000
DRIVER_ABI = 2
DRIVER_CATALOG = Path(__file__).resolve().parent / "profiles" / "cvm0146-evb"
CATALOG_SCHEMA = "ufm-driver-catalog-v1"


@dataclass(frozen=True, slots=True)
class DriverPackage:
    boot_id: bytes
    data: bytes
    digest: bytes
    crc: int


def _catalog_child(parent: Path, name: str) -> Path:
    child = parent / name
    resolved = child.resolve(strict=True)
    if resolved.parent != parent or resolved.name != name or child.is_symlink():
        raise ValueError(f"Driver 配套路径被重定向：{name}")
    return resolved


def _read(path: Path, limit: int) -> bytes:
    with path.open("rb") as source:
        data = source.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f"Driver 配套 {path.name} 超出文件大小限制")
    return data


def _unique(pairs: list[tuple[str, object]]) -> dict:
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Driver 配套 JSON 字段重复：{key}")
        result[key] = value
    return result


def _json(path: Path) -> dict:
    value = json.loads(_read(path, 64 * 1024), object_pairs_hook=_unique)
    if not isinstance(value, dict):
        raise ValueError(f"Driver 配套 {path.name} 不是 JSON 对象")
    return value


def _hex(value: object, digits: int) -> str:
    if not isinstance(value, str) or re.fullmatch(rf"[0-9a-f]{{{digits}}}", value) is None:
        raise ValueError("Driver 配套 Boot ID 或 SHA256 格式非法")
    return value


def _driver_files(root: Path, digest: str, boot_id: bytes) -> DriverPackage:
    folder = _catalog_child(root, digest)
    manifest = _json(_catalog_child(folder, "driver.json"))
    geometry = {
        "abi": DRIVER_ABI,
        "base": DRIVER_BASE,
        "entry": DRIVER_BASE + 1,
        "buffer": DRIVER_BASE + DRIVER_CAPACITY,
    }
    if set(manifest) != set(geometry) | {"length", "sha256", "crc32", "execution_authorized"}:
        raise ValueError("Driver 清单字段缺失或未知")
    for key, expected in geometry.items():
        if type(manifest[key]) is not int or manifest[key] != expected:
            raise ValueError(f"Driver 清单 {key} 不符合 CVM0146 ABI2")
    if manifest["execution_authorized"] is not True:
        raise ValueError("Driver 配套未获发布批准")
    length, crc = manifest["length"], manifest["crc32"]
    if type(length) is not int or not 0 < length <= DRIVER_CAPACITY:
        raise ValueError("Driver 清单长度非法")
    if type(crc) is not int or not 0 <= crc <= 0xffffffff:
        raise ValueError("Driver 清单 CRC32 非法")
    if _hex(manifest["sha256"], 64) != digest:
        raise ValueError("Driver 清单摘要与目录不一致")

    binary = _read(_catalog_child(folder, "driver.bin"), DRIVER_CAPACITY)
    if len(binary) != length or sha256(binary).hexdigest() != digest or zlib.crc32(binary) != crc:
        raise ValueError("Driver BIN 与发布清单长度、SHA256 或 CRC32 不符")
    record = SRecordImage.parse(_read(_catalog_child(folder, "driver.srec"), 64 * 1024).decode("ascii"))
    if record.entry != DRIVER_BASE + 1:
        raise ValueError("Driver SREC 入口不符合 ABI2")
    offset = 0
    for address, data in record.records:
        if address != DRIVER_BASE + offset or data != binary[offset:offset + len(data)]:
            raise ValueError("Driver SREC 必须从固定地址连续覆盖与 BIN 相同的字节")
        offset += len(data)
    if offset != length:
        raise ValueError("Driver SREC 与 BIN 长度不同")
    return DriverPackage(boot_id, binary, bytes.fromhex(digest), crc)


def _catalog(root: Path) -> tuple[Path, dict[str, str]]:
    absolute = root.absolute()
    root = root.resolve(strict=True)
    if absolute != root or absolute.is_symlink() or absolute.is_junction():
        raise ValueError("Driver 配套根目录被重定向")
    catalog = _json(_catalog_child(root, "catalog.json"))
    if set(catalog) != {"schema", "entries"} or catalog["schema"] != CATALOG_SCHEMA:
        raise ValueError("Driver 配套目录格式非法")
    if not isinstance(catalog["entries"], list):
        raise ValueError("Driver 配套 entries 字段非法")

    builds = {}
    prefixes = {}
    for entry in catalog["entries"]:
        if not isinstance(entry, dict) or set(entry) != {"boot_build_id", "driver_sha256"}:
            raise ValueError("Driver 配套目录条目格式非法")
        build = _hex(entry["boot_build_id"], 8)
        digest = _hex(entry["driver_sha256"], 64)
        if build in builds or build == "29c081d4":
            raise ValueError("Driver 配套目录重复使用 Boot ID 或占用了 V1 标识")
        if digest[:8] in prefixes and prefixes[digest[:8]] != digest:
            raise ValueError("Driver 配套目录的 SHA256 短标识冲突")
        builds[build] = digest
        prefixes[digest[:8]] = digest
    return root, builds


def load_driver(boot_id: bytes | None, root: Path = DRIVER_CATALOG) -> DriverPackage:
    """Resolve an approved Boot build to one immutable, checked Driver image."""
    if boot_id is None or len(boot_id) != 4:
        raise ValueError("设备未提供 Boot 构建标识，未请求擦除")
    root, builds = _catalog(root)
    selected = builds.get(boot_id.hex())
    if selected is None:
        raise ValueError("设备 Boot 无已批准的 Driver 配套，未请求擦除")
    return _driver_files(root, selected, boot_id)


def load_recovery_drivers(root: Path = DRIVER_CATALOG) -> dict[bytes, DriverPackage]:
    """Preflight all approved recovery pairs before opening a programming session."""
    root, builds = _catalog(root)
    if not builds:
        raise ValueError("尚无已批准的 V2 恢复配套，未发送恢复请求")
    return {bytes.fromhex(build): _driver_files(root, digest, bytes.fromhex(build))
            for build, digest in builds.items()}

