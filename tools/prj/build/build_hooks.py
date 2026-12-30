"""PRJ BeforeMake and AfterMake. Run from the product directory."""
from pathlib import Path
import argparse
import json
import hashlib
import re
import subprocess
import sys
import time
import tempfile

from artifact_package import file_digest, package
from check_targets import check_layout, require, _payload
from check_pair import shared_contract
from version_artifact import generate

ROOT = Path(__file__).resolve().parents[3]
TARGETS = ("app", "bootloader", "standalone")


def git(root, *args):
    return subprocess.check_output(["git", *args], cwd=root)


def source_identity(root, product=None, source_paths=None):
    """Fingerprint actual tracked and nonignored new working-tree bytes.

    The Git commit identifies history, never substitutes for source contents.
    A changed file hidden by Git index optimization still changes this hash.
    """
    commit = git(root, "rev-parse", "HEAD").strip().decode("ascii")
    # Do not scan unrelated build archives in a shared development workspace.
    scope = []
    if product:
        scope = ["--", "src", "templates", "tools/prj", "scripts/prebuild.py", "project/" + product]
    entries = git(root, "ls-files", "--stage", "-z", *scope)
    tracked = {}
    for entry in filter(None, entries.split(b"\0")):
        meta, name = entry.split(b"\t", 1)
        mode, blob, stage = meta.split()
        require(stage == b"0" and mode in (b"100644", b"100755"),
                "unsupported Git index entry")
        tracked[name] = blob
    extras = set(filter(None, git(root, "ls-files", "--others", "--exclude-standard", "-z", *scope).split(b"\0")))
    if product:
        folder = root / "project" / product
        for p in folder.rglob("*"):
            relative = p.relative_to(folder)
            if relative.parts[0] in ("src", "app", "bootloader", "board", "config", "generated", "linker", "link") or relative.name in (
                    "project.json", product + ".uvprojx", ".gitignore"):
                key = p.relative_to(root).as_posix().encode()
                if p.is_file() and key not in tracked:
                    extras.add(key)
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
        if source_paths is not None:
            source_paths.add(path.resolve())
        blob = hashlib.sha1(b"blob " + str(len(data)).encode("ascii") + b"\0" + data).hexdigest()
        if raw in tracked and blob.encode("ascii") != tracked[raw]:
            dirty = True
    return {"commit": commit, "snapshot_sha256": h.hexdigest(), "dirty": dirty}


def paths(root, target, product=None, modern=False):
    folder = root / "project" / (product or target)
    if modern:
        directory = folder / "build/obj"
        return directory, directory / (product or target), folder / "build/artifact"
    directory = folder / "obj" / target
    return directory, directory / (product or target), directory / "artifact"


def invalidate(directory, out):
    for marker in (out / "manifest.json", out / "boot-verification.json",
                   directory / "verification.json", out / "verification.json"):
        marker.unlink(missing_ok=True)


def validate_project(root, product, target, modern=False):
    sys.path.insert(0, str(root / "tools/prj"))
    from project import make_plan
    plan = make_plan(root, product, "refresh")
    require((plan["version"] >= 3) == modern, "wrong output layout")
    if target == "standalone":
        require(modern and not plan["paired"] and plan["role"] == "cvm0146", "wrong product role")
    else:
        require(plan["paired"] and plan["role"] == "cvm0146_" + target, "wrong product role")
    require(not plan["changes"], "PRJ refresh required")
    return plan


def toolchain_identity(fromelf):
    """Identify the selected linker-output reader and compiler binaries."""
    return {name: file_digest(fromelf.with_name(name)) for name in ("fromelf.exe", "armclang.exe")}


def dependency_paths(folder, directory, plan, fingerprinted):
    """Verify project inputs AC6 actually listed, not just an assumed source tree."""
    generated = {directory / name for name in ("version.h", "ufm_version_bytes.h")}
    used = set()
    for paths in plan["groups"].values():
        for source in paths:
            if not source.endswith(".c"):
                continue
            evidence = directory / (Path(source).stem.lower() + ".d")
            header, separator, names = evidence.read_text(encoding="utf-8").partition(":")
            require(separator and header.endswith(".o"), "invalid AC6 dependency list: " + evidence.name)
            names = names.replace("\\\n", " ")
            arguments = re.findall(r"(?:\\ |\S)+", names)
            paths_read = {(folder / name.replace("\\ ", " ")).resolve() for name in arguments}
            require((folder / source).resolve() in paths_read, "wrong AC6 source: " + evidence.name)
            for path in paths_read:
                require(path in fingerprinted or path in generated,
                        "AC6 input missing from build snapshot: " + str(path))
            used.update(paths_read)
    return used


def before(root, target, fromelf=None, product=None, modern=False):
    directory, _, out = paths(root, target, product, modern)
    directory.mkdir(parents=True, exist_ok=True)
    marker = directory / ".build_attempt.json"
    marker.unlink(missing_ok=True)
    invalidate(directory, out)
    started = time.time_ns()
    subprocess.run([sys.executable, str(root / "scripts" / "prebuild.py"), "--output-dir", str(directory)],
                   cwd=root, check=True)
    identity = source_identity(root, product)
    identity["version_header_sha256"] = file_digest(directory / "version.h")
    require(fromelf is not None, "missing selected compiler for version generation")
    attempt = {"target": target, "project": product, "started_ns": started,
               "toolchain": toolchain_identity(fromelf), "source": identity,
               "output_layout": "v3" if modern else "legacy"}
    if target != "standalone":
        record = generate(directory, target, identity, fromelf)
        attempt["version_record"] = record.hex()
        attempt["generated_record_sha256"] = file_digest(directory / "ufm_version_bytes.h")
    marker.write_text(json.dumps(attempt), encoding="utf8")
    print(f"UFM BeforeMake {target}: version generated; candidate invalidated")


def verify_standalone(prefix, fromelf, plan):
    """Verify actual raw linked outputs without inventing a downloadable package."""
    image, _, _, raw_size = _payload(prefix.with_suffix(".hex"), plan["start"],
                                     plan["start"] + plan["size"])
    text = prefix.with_suffix(".map").read_text(errors="replace")
    region = re.search(r"Load Region LR_m_text \(Base: (0x\w+), Size: (0x\w+), Max: (0x\w+)", text)
    require(region and int(region[1], 16) == plan["start"] and
            int(region[2], 16) == raw_size and int(region[3], 16) == plan["size"],
            "standalone MAP/HEX load extent mismatch")
    with tempfile.TemporaryDirectory(dir=prefix.parent) as scratch:
        exported = Path(scratch) / "image.hex"
        subprocess.run([str(fromelf), "--i32combined", "--output", str(exported),
                        str(prefix.with_suffix(".axf"))], check=True)
        require(exported.read_bytes() == prefix.with_suffix(".hex").read_bytes(),
                "standalone AXF/HEX mismatch")
    require(len(image) <= plan["size"], "standalone slot overflow")
    return {ext + "_sha256": file_digest(prefix.with_suffix("." + ext))
            for ext in ("hex", "map", "axf")}


def after(root, target, fromelf, product, plan, modern=False):
    directory, prefix, out = paths(root, target, product, modern)
    marker = directory / ".build_attempt.json"
    invalidate(directory, out)
    attempt = json.loads(marker.read_text(encoding="utf8"))
    marker.unlink()
    require(attempt["target"] == target and attempt.get("project") == product and
            attempt.get("output_layout", "legacy") == ("v3" if modern else "legacy"),
            "different build attempt")
    require(attempt.get("toolchain") == toolchain_identity(fromelf), "toolchain changed during build")
    for ext in ("hex", "map", "axf"):
        path = prefix.with_suffix("." + ext)
        require(path.is_file() and path.stat().st_mtime_ns >= attempt["started_ns"],
                "missing or stale linked input: " + path.name + "; Rebuild target")
    fingerprinted = set()
    stamp = source_identity(root, product, fingerprinted)
    used = dependency_paths(directory.parent.parent, directory, plan, fingerprinted)
    stamp["version_header_sha256"] = file_digest(directory / "version.h")
    require(stamp == attempt["source"], "source or build version changed")
    text = prefix.with_suffix(".map").read_text(errors="replace")
    origin = "main" if target == "app" else "system_cvm0146"
    require(re.search(r"^\s+SystemInit\s+0x\w+\s+Thumb Code\s+\d+\s+" + origin + r"\.o\b", text, re.M),
            "SystemInit owner mismatch")
    if target == "standalone":
        inputs = verify_standalone(prefix, fromelf, plan)
        report = {"project": product, "role": "standalone", "target": target,
                  "source": stamp, "inputs": inputs, "output_layout": "v3",
                  "execution_authorized": False}
        print(f"UFM AfterMake {target}: verified linked outputs only")
    else:
        require(file_digest(directory / "ufm_version_bytes.h") == attempt["generated_record_sha256"],
                "generated version bytes changed")
        record = bytes.fromhex(attempt["version_record"])
        handoff = check_layout(text, target)
        contract = shared_contract(root, used, handoff, record,
                                   product if plan["version"] >= 4 else None)
        doc = package(prefix, out, target, stamp, fromelf, expected_version=record, modern=modern)
        report = {"project": product, "role": doc["role"], "build": record[12:16].hex(),
                  "inputs": doc["inputs"], "payload": doc["payload"], "source": stamp,
                  "layout": doc["layout"], "target": target, "pair": contract}
        if modern:
            report["output_layout"] = "v3"
        print(f"UFM version record {target}: fixed region verified, build ID {record[12:16].hex().upper()}")
        print(f"UFM AfterMake {target}: verified offline {doc['payload']['byte_length']} bytes")
    report_dir = out if modern else directory
    report_dir.mkdir(parents=True, exist_ok=True)
    temp = report_dir / ".verification.tmp"
    temp.write_text(json.dumps(report, indent=2), encoding="utf8")
    temp.replace(report_dir / "verification.json")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", choices=("before", "after"))
    parser.add_argument("target", choices=tuple(TARGETS))
    parser.add_argument("--compiler-include", type=Path)
    parser.add_argument("--layout", choices=("legacy", "v3"), default="legacy")
    args = parser.parse_args()
    # Invalidate before checking even the toolchain path. Missing/unusable
    # compiler information must not leave a previous candidate current.
    folder = Path.cwd().resolve()
    require(folder.parent == ROOT / "project", "run in a PRJ product directory")
    modern = args.layout == "v3"
    directory, _, out = paths(ROOT, args.target, folder.name, modern)
    require(directory.resolve().is_relative_to(folder) and out.resolve().is_relative_to(folder),
            "output outside product directory")
    invalidate(directory, out)
    if args.stage == "before":
        (directory / ".build_attempt.json").unlink(missing_ok=True)
    plan = validate_project(ROOT, folder.name, args.target, modern)
    require(args.compiler_include is not None, "missing selected compiler include directory")
    include = args.compiler_include.resolve()
    fromelf = next((p / "bin" / "fromelf.exe" for p in (include, *include.parents)
                    if (p / "bin" / "fromelf.exe").is_file()), None)
    require(fromelf is not None, "selected compiler fromelf.exe not found")
    if args.stage == "before":
        before(ROOT, args.target, fromelf, folder.name, modern)
    else:
        try:
            after(ROOT, args.target, fromelf, folder.name, plan, modern)
        except Exception:
            invalidate(directory, out)
            raise
