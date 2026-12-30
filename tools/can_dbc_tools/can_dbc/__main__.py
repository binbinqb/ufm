import argparse
import json
from pathlib import Path
import sys

from .batch import output_path
from .project import load, plan
from .generator import checked_manifest, generate, render


def main():
    parser = argparse.ArgumentParser(description="Classic CAN DBC → cantools + DbcComm")
    parser.add_argument("action", nargs="?", default="gui",
                        choices=["gui", "inspect", "hardware", "hardware-export",
                                 "validate", "generate", "check", "compare-dbc", "manifest"])
    parser.add_argument("project", type=Path, nargs="?",
                        default=Path(__file__).resolve().parents[1] / "cvm0146.json")
    parser.add_argument("-o", "--output", type=Path, help="Override output directory")
    parser.add_argument("--rx-budget", type=int, help="hardware: 每口 RX 邮箱预算 1..16")
    parser.add_argument("--uds", choices=["auto", "evb", "off"], help="hardware: CAN0 诊断来源")
    parser.add_argument("--channel", type=int, help="compare-dbc: physical CAN channel number")
    parser.add_argument("--dbc", type=Path, help="compare-dbc: proposed replacement DBC file")
    args = parser.parse_args()
    if args.action == "compare-dbc":
        from .replacement import audit
        if args.channel is None or args.dbc is None or args.output or args.uds or args.rx_budget is not None:
            parser.error("compare-dbc PROJECT requires --channel N --dbc FILE; it does not write output")
        path = args.project.resolve()
        doc = load(path)
        for index, bus in enumerate(doc["buses"]):
            if bus["channel"] == args.channel:
                report = audit(path, doc, None, index, args.dbc)
                print(json.dumps(report, ensure_ascii=False, indent=2))
                return int(bool(report["errors"]))
        parser.error(f"CAN{args.channel} is not configured")
    if args.channel is not None or args.dbc is not None:
        parser.error("--channel and --dbc require compare-dbc")
    if args.action == "hardware-export":
        from .hardware_export import export_hardware
        if not args.output:
            parser.error("hardware-export 需要 -o 指定隔离输出目录")
        print(export_hardware(load(args.project), args.project, args.output,
                              args.rx_budget, args.uds or "auto"))
        return 0
    if args.action == "hardware":
        from .hardware import preview
        if args.output:
            parser.error("hardware 只向标准输出打印预览，不写生成目录")
        result = preview(load(args.project), args.project,
                         args.rx_budget, args.uds or "auto")
        print(json.dumps(result, ensure_ascii=False, indent=2))
        return 0 if result["valid"] else 1
    if args.rx_budget is not None or args.uds is not None:
        parser.error("--rx-budget 和 --uds 仅用于 hardware 或 hardware-export")
    if args.action == "gui":
        from .gui import run
        return run(args.project.resolve())
    if args.action == "manifest":
        if args.output:
            parser.error("manifest is read-only and does not accept -o")
        entry = output_path(args.project)
        product = entry.parent.parent.parent
        if entry != product / "config/can/can.json":
            raise ValueError("manifest requires config/can/can.json")
        doc = load(entry)
        if doc.get("hardware_profile") != "standard":
            raise ValueError("manifest requires standard profile")
        p = plan(doc, entry.parent, product_root=product)
        print(json.dumps(checked_manifest(p), ensure_ascii=False))
        return 0
    p = plan(load(args.project), args.project.resolve().parent)
    if args.output:
        p.output = output_path(args.output)
    if args.action == "inspect":
        print(json.dumps(p.rows(), ensure_ascii=False, indent=2))
        return 0
    if args.action == "validate":
        render(p)
        print(f"OK: {len(p.frames)} frames")
        return 0
    changed = generate(p, check=args.action == "check")
    print(p.output, ", ".join(changed) or "up to date")
    return int(args.action == "check" and bool(changed))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        sys.exit(2)
