"""Verify BL01 APP artifact integrity offline. Not signature or authorization. Author: binbina."""

from dataclasses import dataclass
from hashlib import sha256
import json
from pathlib import Path
import re

from firmware_image import FirmwareImage, CAPACITY
from srecord_image import SRecordImage, MAX_FILE

SCHEMA = "ufm-image-artifact-v1"
MAX_MANIFEST = 64 * 1024


@dataclass(frozen=True, slots=True)
class AppManifestResult:
    record: SRecordImage
    image: FirmwareImage
    commit: str
    snapshot_sha256: str
    dirty: bool
    srec_sha256: str
    bin_sha256: str


def _read_bounded(path: Path, limit: int) -> bytes:
    with path.open("rb") as source:
        data = source.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f"{path.name} 超出文件大小限制")
    return data


def _keys(value: object, expected: set[str], where: str) -> dict:
    if not isinstance(value, dict) or set(value) != expected:
        raise ValueError(f"清单 {where} 字段缺失或未知")
    return value


def _unique(pairs: list[tuple[str, object]]) -> dict:
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"清单 JSON 字段重复：{key}")
        result[key] = value
    return result


def _digest(value: object, digits: int, key: str) -> str:
    if not isinstance(value, str) or re.fullmatch(rf"[0-9a-f]{{{digits}}}", value) is None:
        raise ValueError(f"清单 {key} 格式非法")
    return value


def _artifact(root: Path, entry: dict, basename: str, limit: int) -> tuple[Path, bytes, str]:
    _keys(entry, {"name", "sha256"}, basename)
    if entry["name"] != basename:
        raise ValueError(f"清单文件角色名必须为 {basename}")
    expected = _digest(entry["sha256"], 64, basename)
    path = (root / basename).resolve(strict=True)
    if path.parent != root or path.name != basename:
        raise ValueError(f"{basename} 不在清单目录或路径被重定向")
    data = _read_bounded(path, limit)
    actual = sha256(data).hexdigest()
    if actual != expected:
        raise ValueError(f"{basename} SHA256 不匹配")
    return path, data, actual


def verify_app_manifest(manifest_path: str | Path, selected_srec: str | Path) -> AppManifestResult:
    """Compare source SREC and sibling BIN to the offline declared payload."""
    path = Path(manifest_path).resolve(strict=True)
    root = path.parent
    manifest = json.loads(_read_bounded(path, MAX_MANIFEST).decode("utf-8"), object_pairs_hook=_unique)
    _keys(manifest, {"schema", "platform", "layout", "role", "target", "execution_authorized",
                     "source", "inputs", "payload", "files"}, "root")
    if (manifest["schema"], manifest["platform"], manifest["layout"], manifest["role"], manifest["target"]) != (
            SCHEMA, "CVM0146-evb", "cvm0146-single-slot-v1", "app", "app"):
        raise ValueError("清单不属于当前 CVM0146 单槽 APP 合同")
    if manifest["execution_authorized"] is not False:
        raise ValueError("本工具不接受执行授权清单")

    # Provenance and build-input digests are declared fields, not independently
    # verified by this verifier; the source/AXF/HEX/MAP are not consumed here.
    source = _keys(manifest["source"], {"commit", "snapshot_sha256", "dirty", "version_header_sha256"}, "source")
    commit = _digest(source["commit"], 40, "source.commit")
    snapshot = _digest(source["snapshot_sha256"], 64, "source.snapshot_sha256")
    _digest(source["version_header_sha256"], 64, "source.version_header_sha256")
    if type(source["dirty"]) is not bool:
        raise ValueError("清单 source.dirty 类型非法")
    inputs = _keys(manifest["inputs"], {"hex_sha256", "map_sha256", "axf_sha256"}, "inputs")
    for key, value in inputs.items():
        _digest(value, 64, f"inputs.{key}")

    payload = _keys(manifest["payload"], {"byte_length", "sha256", "crc32"}, "payload")
    length = payload["byte_length"]
    if type(length) is not int or not 16 <= length <= CAPACITY or length % 8:
        raise ValueError("清单 APP 归一载荷长度非法")
    expected_payload = _digest(payload["sha256"], 64, "payload.sha256")
    expected_crc = _digest(payload["crc32"], 8, "payload.crc32")

    files = _keys(manifest["files"], {"srec", "bin"}, "files")
    actual_path, srec_data, srec_sha = _artifact(root, files["srec"], "app.srec", MAX_FILE)
    if Path(selected_srec).resolve(strict=True) != actual_path:
        raise ValueError("选中的 APP SREC 不是该清单绑定的 app.srec")
    _, binary, bin_sha = _artifact(root, files["bin"], "app.bin", CAPACITY)

    # Hash and parse the very same read; a file selection cannot race a second read.
    record = SRecordImage.parse(srec_data.decode("ascii"))
    image = FirmwareImage.from_srecord(record)
    if len(image.data) != length or len(binary) != length or image.data != binary:
        raise ValueError("SREC 归一载荷与 BIN 或清单长度不一致")
    if sha256(image.data).hexdigest() != expected_payload or f"{image.crc:08x}" != expected_crc:
        raise ValueError("归一 APP SHA256 或 CRC32 不一致")

    # The canonical BL01 S7 has the actual vector reset address. This is a
    # packaging contract only: neither the parser nor this tool executes it.
    if record.entry != int.from_bytes(image.data[4:8], "little"):
        raise ValueError("单 APP 发布清单要求 S7 声明值与 reset 向量一致")
    return AppManifestResult(record, image, commit, snapshot, source["dirty"], srec_sha, bin_sha)
