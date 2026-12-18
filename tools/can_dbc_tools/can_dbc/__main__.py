import argparse
import json
from pathlib import Path
import sys

from .project import load, plan
from .generator import generate, render


def main():
    parser = argparse.ArgumentParser(description="Classic CAN DBC → cantools + DbcComm")
    parser.add_argument("action", nargs="?", default="gui",
                        choices=["gui", "inspect", "validate", "generate", "check"])
    parser.add_argument("project", type=Path, nargs="?",
                        default=Path(__file__).resolve().parents[1] / "cvm0146.json")
    parser.add_argument("-o", "--output", type=Path, help="Override output directory")
    args = parser.parse_args()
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
