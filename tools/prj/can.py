"""Read the authoritative standard CAN batch; never repair or discover sources recursively."""
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys


ENTRY = "config/can/can.json"
OUTPUT = "generated/can"
MANIFEST = "manifest.json"
TRANSACTION = ".can-dbc-transaction"


def checked_path(folder, relative):
    """Reject escaping paths, redirections and unsafe path components."""
    if not isinstance(relative, str):
        raise ValueError("CAN path must be a string")
    path = folder
    if relative == ".":
        return path
    for part in relative.split("/"):
        if not re.fullmatch("[A-Za-z0-9_.-]+", part) or part.endswith("."):
            raise ValueError("Invalid CAN product path: " + relative)
        path = path / part
        try:
            info = path.lstat()
        except FileNotFoundError:
            continue
        if path.is_symlink() or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError("Redirected CAN product path: " + relative)
    return path


def require_idle(output):
    if os.path.lexists(output / TRANSACTION):
        raise ValueError("CAN output batch active or incomplete; see DBC-07 recovery instructions")


def collect(root, folder, values):
    """Only DBC-enabled products consume generated CAN outputs."""
    result = {"sources": [], "includes": [], "files": [], "digest": None}
    if values.get("CONFIG_DBC") != "1":
        return result
    if values.get("CONFIG_CANIF") != "1":
        raise ValueError("DBC requires CanIf")
    entry = checked_path(folder, ENTRY)
    if not entry.is_file():
        raise ValueError("DBC requires config/can/can.json; create the raw project first, then configure/generate CAN")
    output = checked_path(folder, OUTPUT)
    require_idle(output)
    cli = root / "tools/can_dbc_tools"
    if not (cli / "__main__.py").is_file():
        raise ValueError("CAN generator unavailable: tools/can_dbc_tools")
    try:
        check = subprocess.run([sys.executable, "-B", "-X", "utf8", str(cli), "manifest", str(entry)],
                               capture_output=True, text=True, encoding="utf-8", timeout=60)
    except subprocess.TimeoutExpired as exc:
        raise ValueError("CAN manifest check timed out; run can_dbc_tools check independently") from exc
    if check.returncode:
        detail = check.stderr.strip() or check.stdout.strip()
        raise ValueError("CAN manifest check failed (install tools/can_dbc_tools/requirements.txt if needed): " + detail)
    manifest = json.loads(check.stdout)
    if not isinstance(manifest, dict) or manifest.get("schema") != 1 or manifest.get("generator") != "can_dbc_tools":
        raise ValueError("Unsupported standard CAN manifest")
    channels = manifest.get("channels")
    if not isinstance(channels, list) or not channels or any(type(ch) is not int or not 0 <= ch < 4 for ch in channels):
        raise ValueError("Invalid CAN manifest channels")
    for ch in channels:
        if values.get(f"CONFIG_DRIVER_CAN{ch}") != "1":
            raise ValueError(f"CAN{ch} is required by the CAN manifest but is not enabled")
    if manifest.get("requires") != ["CANIF", "DBC"]:
        raise ValueError("Unsupported CAN manifest dependencies")
    files = manifest.get("files")
    sources = manifest.get("sources")
    includes = manifest.get("include_dirs")
    if not isinstance(files, dict) or not isinstance(sources, list) or not isinstance(includes, list):
        raise ValueError("Invalid CAN manifest file lists")
    if (not all(isinstance(name, str) for name in files)
            or len(set(name.casefold() for name in files)) != len(files)
            or sources != sorted(name for name in files if name.endswith(".c"))
            or includes != sorted({Path(name).parent.as_posix() for name in files if name.endswith(".h")})):
        raise ValueError("Inconsistent CAN manifest file lists")
    # The CAN tool already checked render freshness; reread the published bytes to reject
    # a batch change between CLI return and this preview. Build/generate must not overlap.
    require_idle(output)
    for name, digest in files.items():
        if name in (".", MANIFEST) or not re.fullmatch("[0-9a-f]{64}", str(digest)):
            raise ValueError("Invalid CAN manifest file: " + name)
        path = checked_path(output, name)
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError("CAN output changed after validation: " + name)
    published = checked_path(output, MANIFEST)
    if not published.is_file() or json.loads(published.read_bytes()) != manifest:
        raise ValueError("CAN manifest changed after validation")
    require_idle(output)
    result["sources"] = [(output / name).relative_to(folder).as_posix() for name in sources]
    result["includes"] = [(output / name).relative_to(folder).as_posix() for name in includes]
    result["files"] = [(output / name).relative_to(folder).as_posix() for name in sorted(files)] + [OUTPUT + "/" + MANIFEST]
    result["digest"] = hashlib.sha256(json.dumps(manifest, sort_keys=True).encode()).hexdigest()
    return result
