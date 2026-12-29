"""Keil APP/Boot build hooks. Run only in the selected repository.

BeforeMake: invalidate old candidate, run existing scripts/prebuild.py and stamp.
AfterMake: require this build's fresh AXF/MAP/HEX; verify and publish offline
APP or read-only Boot manufacturing artifacts. No hardware and no driver loader.
"""
from pathlib import Path
import argparse
import json
import hashlib
import subprocess
import sys
import time

from artifact_package import file_digest, package
from check_targets import require
from version_artifact import generate

ROOT = Path(__file__).resolve().parents[2]
TARGETS = {"app": "app", "bootloader": "bootloader", "boot_bench": "bootloader"}


def git(root, *args):
    return subprocess.check_output(["git", *args], cwd=root)


def source_identity(root):
    """Fingerprint actual tracked and nonignored new working-tree bytes.

    The Git commit identifies history, never substitutes for source contents.
    A changed file hidden by Git index optimization still changes this hash.
    """
    commit = git(root, "rev-parse", "HEAD").strip().decode("ascii")
    entries = git(root, "ls-files", "--stage", "-z")
    tracked = {}
    for entry in filter(None, entries.split(b"\0")):
        meta, name = entry.split(b"\t", 1)
        mode, blob, stage = meta.split()
        require(stage == b"0" and mode in (b"100644", b"100755"),
                "unsupported Git index entry")
        tracked[name] = blob
    extras = set(filter(None, git(root, "ls-files", "--others", "--exclude-standard", "-z").split(b"\0")))
    # During candidate development these two newly added ignore files can
    # themselves match a legacy ignore pattern. Their contents affect builds.
    for name in (b"project/app/.gitignore", b"project/bootloader/.gitignore"):
        if name not in tracked and (root / name.decode("utf8")).exists():
            extras.add(name)
    h = hashlib.sha256()
    h.update(commit.encode("ascii") + b"\0")
    dirty = bool(extras or git(root, "diff", "--binary", "--cached", "HEAD", "--"))
    for raw in sorted(set(tracked) | extras):
        path = root / raw.decode("utf8")
        require(path.resolve().is_relative_to(root.resolve()) and not path.is_symlink(),
                "source path outside repository or symbolic link")
        h.update(raw + b"\0")
        if not path.exists():
            h.update(b"deleted\0")
            dirty = True
            continue
        require(path.is_file(), "source is not a regular file")
        data = path.read_bytes()
        h.update(hashlib.sha256(data).digest())
        blob = hashlib.sha1(b"blob " + str(len(data)).encode("ascii") + b"\0" + data).hexdigest()
        if raw in tracked and blob.encode("ascii") != tracked[raw]:
            dirty = True
    return {"commit": commit, "snapshot_sha256": h.hexdigest(), "dirty": dirty}


def paths(root, target):
    directory = root / "project" / TARGETS[target] / "obj" / target
    return directory, directory / target, directory / "artifact"


def before(root, target, fromelf=None):
    directory, _, out = paths(root, target)
    directory.mkdir(parents=True, exist_ok=True)
    marker = directory / ".build_attempt.json"
    marker.unlink(missing_ok=True)
    (out / "manifest.json").unlink(missing_ok=True)
    started = time.time_ns()
    subprocess.run([sys.executable, str(root / "scripts" / "prebuild.py")],
                   cwd=root, check=True)
    identity = source_identity(root)
    identity["version_header_sha256"] = file_digest(root / "version.h")
    require(fromelf is not None, "missing selected compiler for version generation")
    record = generate(directory, target, identity, fromelf)
    marker.write_text(json.dumps({"target": target, "started_ns": started,
                                  "source": identity, "version_record": record.hex(),
                                  "generated_record_sha256": file_digest(directory / "ufm_version_bytes.h")}),
                      encoding="utf8")
    print(f"UFM BeforeMake {target}: version generated; candidate invalidated")


def after(root, target, fromelf):
    require(target != "boot_bench", "engineering driver output is not enabled")
    directory, prefix, out = paths(root, target)
    marker = directory / ".build_attempt.json"
    (out / "manifest.json").unlink(missing_ok=True)
    attempt = json.loads(marker.read_text(encoding="utf8"))
    marker.unlink()
    require(attempt["target"] == target, "different build attempt")
    for ext in ("hex", "map", "axf"):
        path = prefix.with_suffix("." + ext)
        require(path.is_file() and path.stat().st_mtime_ns >= attempt["started_ns"],
                "missing or stale linked input: " + path.name + "; Rebuild target")
    stamp = source_identity(root)
    stamp["version_header_sha256"] = file_digest(root / "version.h")
    require(stamp == attempt["source"], "source or build version changed")
    require(file_digest(directory / "ufm_version_bytes.h") == attempt["generated_record_sha256"],
            "generated version bytes changed")
    record = bytes.fromhex(attempt["version_record"])
    doc = package(prefix, out, target, stamp, fromelf, expected_version=record)
    print(f"UFM version record {target}: fixed region verified, build ID {record[12:16].hex().upper()}")
    print(f"UFM AfterMake {target}: verified offline {doc['payload']['byte_length']} bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", choices=("before", "after"))
    parser.add_argument("target", choices=tuple(TARGETS))
    parser.add_argument("--compiler-include", type=Path)
    args = parser.parse_args()
    # Invalidate before checking even the toolchain path. Missing/unusable
    # compiler information must not leave a previous candidate current.
    directory, _, out = paths(ROOT, args.target)
    (out / "manifest.json").unlink(missing_ok=True)
    if args.stage == "before":
        (directory / ".build_attempt.json").unlink(missing_ok=True)
    require(args.compiler_include is not None, "missing selected compiler include directory")
    include = args.compiler_include.resolve()
    fromelf = next((p / "bin" / "fromelf.exe" for p in (include, *include.parents)
                    if (p / "bin" / "fromelf.exe").is_file()), None)
    require(fromelf is not None, "selected compiler fromelf.exe not found")
    if args.stage == "before":
        before(ROOT, args.target, fromelf)
    else:
        after(ROOT, args.target, fromelf)
