import argparse
import json
from pathlib import Path
import sys

from .project import load, plan
from .generator import generate, render


def main():
    parser = argparse.ArgumentParser(description="Classic CAN DBC → cantools + DbcComm")
    parser.add_argument("action", nargs="?", default="gui",
                        choices=["gui", "inspect", "hardware", "hardware-export",
                                 "validate", "generate", "check"])
    parser.add_argument("project", type=Path, nargs="?",
                        default=Path(__file__).resolve().parents[1] / "cvm0146.json")
    parser.add_argument("-o", "--output", type=Path, help="Override output directory")
    parser.add_argument("--rx-budget", type=int, help="hardware: 每口 RX 邮箱预算 1..16")
    parser.add_argument("--uds", choices=["auto", "evb", "off"], help="hardware: CAN0 诊断来源")
    args = parser.parse_args()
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
    p = plan(load(args.project), args.project.resolve().parent)
    if args.output:
        p.output = args.output.resolve()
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
