"""Compare the offline PRJ Boot and APP build outputs. No device access."""
import argparse
import json
from pathlib import Path
import re

from artifact_package import file_digest, strict_object, verify_manifest
from check_targets import check_layout, require
from version_artifact import layout, verify_record

PAIR_INPUTS = (
    "src/boards/cvm0146_evb/board_cfg.c",
    "src/boards/cvm0146_evb/board_cfg.h",
    "src/boards/cvm0146_evb/diag/evb_link.c",
    "src/boards/cvm0146_evb/diag/evb_link.h",
    "src/mid/boot/boot_handoff.h",
    "src/mid/boot/boot_layout.h",
    "src/mid/boot/boot_version_layout.h",
    "src/mid/isotp/isotp.c",
    "src/mid/isotp/isotp.h",
)


def read_number(path, pattern):
    match = re.search(pattern, path.read_text(encoding="utf-8"), re.M)
    require(match, "EVB link contract value missing: " + path.name)
    return int(match[1], 0)


LOCAL_BOARD_INPUTS = (
    "board/board_cfg.c", "board/board_cfg.h",
    "board/board_can.c", "board/board_can.h",
    "board/board_bsp.c", "board/board_bsp.h",
)
SHARED_PROTOCOL_INPUTS = (
    "src/mid/uds/stack/uds.c", "src/mid/uds/stack/uds.h",
    "src/mid/uds/user/uds_service10.c", "src/mid/uds/user/uds_service10.h",
    "src/mid/uds/user/uds_service22.c", "src/mid/uds/user/uds_service22.h",
)


def shared_contract(root, used_paths, handoff, record, product=None):
    """Capture linked layout and shared configuration from the verified AC6 inputs."""
    sources = {}
    inputs = PAIR_INPUTS
    if product is not None:
        inputs = PAIR_INPUTS[4:] + SHARED_PROTOCOL_INPUTS
    for name in inputs:
        path = (root / name).resolve()
        same_name = {p for p in used_paths if p.name.lower() == path.name.lower()}
        # Version layout is an input to the build hook as well as the C version reader.
        # The Boot image does not need to compile the reader.
        if name.endswith("/boot_version_layout.h"):
            require(not same_name or same_name == {path}, "version layout header shadowed")
        else:
            require(same_name == {path}, "paired input missing or shadowed: " + name)
        sources[name] = file_digest(path)
    link = root / "src/boards/cvm0146_evb/diag/evb_link.c"
    board = root / "src/boards/cvm0146_evb/board_cfg.c"
    role_inputs = {}
    if product is not None:
        for name in LOCAL_BOARD_INPUTS:
            path = (root / "project" / product / name).resolve()
            matches = {p for p in used_paths if p.name.lower() == path.name.lower()}
            require(matches == {path}, "private board input missing or shadowed: " + name)
            role_inputs[name] = file_digest(path)
        require(not any(p.is_relative_to(root / "src/boards/cvm0146_evb") for p in used_paths),
                "old shared EVB board dependency")
        link = root / "project" / product / "board/board_can.c"
        board = root / "project" / product / "board/board_cfg.c"
    result = {
        "schema": 2 if product is not None else 1,
        "handoff": handoff,
        "version_record_schema": record[4],
        "can0": {
            "request_id": read_number(link, r"^#define DIAG_REQUEST\s+\((0x[0-9a-fA-F]+)U\)"),
            "response_id": read_number(link, r"^#define DIAG_RESPONSE\s+\((0x[0-9a-fA-F]+)U\)"),
            "baud": read_number(board, r"^\s*cfg\.baud\s*=\s*(\d+)U;"),
        },
        "inputs": sources,
    }
    if product is not None:
        result["board_inputs"] = role_inputs
    return result


def check_build(prefix, binary, target, report):
    """以链接得到的版本记录核对发布 BIN 和报告，两个角色的 ID 各自独立。"""
    offset, _, _ = layout()
    record = verify_record(prefix, target)
    require(binary[offset:offset + len(record)] == record,
            target + ": BIN/HEX version record mismatch")
    require(report.get("build") == record[12:16].hex(),
            target + ": verification build ID mismatch")
    require(report["pair"]["version_record_schema"] == record[4],
            target + ": version schema mismatch")


def read_output(directory, target):
    """Recheck raw output digests and the canonical artifacts associated with this report."""
    modern = directory.name == "artifact" and directory.parent.name == "build"
    verification = json.loads((directory / "verification.json").read_text(encoding="utf8"),
                              object_pairs_hook=strict_object)
    require(verification.get("output_layout", "legacy") == ("v3" if modern else "legacy"),
            "wrong verification output layout")
    artifact = directory if modern else directory / "artifact"
    raw = directory.parent / "obj" if modern else directory
    project = verification.get("project", "")
    require(re.fullmatch(r"[A-Za-z][A-Za-z0-9_]{0,47}", project), "invalid project name")
    manifest_name, role = ("manifest.json", "app")
    if target == "bootloader":
        manifest_name, role = ("boot-verification.json", "boot-engineering")
    if modern:
        manifest_name = "manifest.json"
    manifest = verify_manifest(artifact / manifest_name, role)
    require(verification["target"] == target and verification["role"] == role, "wrong paired role")
    for field in ("source", "inputs", "payload", "layout"):
        require(verification[field] == manifest[field], "report/manifest mismatch: " + field)
    for suffix in ("axf", "map", "hex"):
        require(file_digest(raw / f"{project}.{suffix}") == manifest["inputs"][suffix + "_sha256"],
                "stale or changed linked output: " + suffix)
    check_build(raw / project, (artifact / manifest["files"]["bin"]["name"]).read_bytes(),
                target, verification)
    contract = verification["pair"]
    require(type(contract) is dict and contract.get("schema") in (1, 2), "unsupported pair schema")
    if contract["schema"] == 2:
        require(modern, "private board contract requires modern output")
        board = contract.get("board_inputs")
        require(type(board) is dict and set(board) == set(LOCAL_BOARD_INPUTS),
                "private board evidence incomplete")
        require(all(isinstance(v, str) and re.fullmatch(r"[0-9a-f]{64}", v) for v in board.values()),
                "invalid private board digest")
        require(set(contract["inputs"]) == set(PAIR_INPUTS[4:] + SHARED_PROTOCOL_INPUTS),
                "shared protocol evidence incomplete")
    require(contract.get("handoff") == check_layout((raw / f"{project}.map").read_text(
            encoding="utf8", errors="replace"), target), "conflicting linked handoff")
    return verification


def verify_sources(root, report):
    """只在明确提供原构建源码时核对。两个产品的私有板级文件无需相同。"""
    contract = report["pair"]
    require(contract["schema"] == 2, "source check requires v4")
    for name in PAIR_INPUTS[4:] + SHARED_PROTOCOL_INPUTS:
        require(file_digest(root / name) == contract["inputs"][name], "source changed: " + name)
    for name in LOCAL_BOARD_INPUTS:
        path = root / "project" / report["project"] / name
        require(file_digest(path) == contract["board_inputs"][name], "board changed: " + name)


def check_contract(boot, app, frozen=None):
    """默认核对全部共享输入。冻结配套要求绑定两份确切镜像和已归档回归证据。"""
    require(boot["layout"] == app["layout"], "incompatible Flash layouts")
    for field in ("schema", "handoff", "version_record_schema", "can0"):
        require(boot["pair"][field] == app["pair"][field], "incompatible shared contract: " + field)
    left, right = boot["pair"]["inputs"], app["pair"]["inputs"]
    if frozen is None:
        require(left == right, "incompatible shared contract: inputs")
        return
    require(boot["pair"]["schema"] == 2, "frozen pairing requires v4")
    for name in PAIR_INPUTS[4:7]:
        require(left[name] == right[name], "incompatible Boot interface: " + name)
    evidence = json.loads(frozen.read_text(encoding="utf8"), object_pairs_hook=strict_object)
    require(isinstance(evidence, dict) and evidence.get("schema") == "ufm-pair-regression-v1",
            "invalid regression record")
    require(evidence.get("result") == "PASS" and type(evidence.get("rounds")) is int
            and evidence["rounds"] > 0, "missing successful board regression")
    for role, report in (("bootloader", boot), ("app", app)):
        require(evidence.get(role) == report["payload"]["sha256"], role + ": untested image pair")
        require(evidence.get(role + "_inputs") == report["pair"]["inputs"],
                role + ": regression inputs differ")


def verify_pair(boot_dir, app_dir, *, frozen=None, boot_root=None, app_root=None):
    boot = read_output(boot_dir, "bootloader")
    app = read_output(app_dir, "app")
    if boot_root is not None:
        verify_sources(boot_root, boot)
    if app_root is not None:
        verify_sources(app_root, app)
    check_contract(boot, app, frozen)
    return boot["project"], app["project"], boot["pair"]["can0"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("boot_output", type=Path, help="Boot product build/artifact (v3) or obj/bootloader (v2)")
    parser.add_argument("app_output", type=Path, help="APP product build/artifact (v3) or obj/app (v2)")
    parser.add_argument("--frozen", type=Path, help="archived board regression JSON for this exact pair")
    parser.add_argument("--boot-root", type=Path, help="original Boot source checkout")
    parser.add_argument("--app-root", type=Path, help="original APP source checkout")
    args = parser.parse_args()
    try:
        boot, app, bus = verify_pair(args.boot_output, args.app_output, frozen=args.frozen,
                                      boot_root=args.boot_root, app_root=args.app_root)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"UFM pair check failed: {error}\n")
    if args.boot_root is None or args.app_root is None:
        print("Source trees not both rechecked. Offline reports do not authenticate board evidence.")
    print(f"UFM pair matches: {boot} + {app}; CAN0 {bus['baud']} bit/s, "
          f"{bus['request_id']:#05x}/{bus['response_id']:#05x}. Offline verification only.")


if __name__ == "__main__":
    main()

