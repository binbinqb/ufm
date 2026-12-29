"""Render the CAN0 bench matrix into an isolated UFM build copy only."""
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/can_dbc_tools"))
from can_dbc.hardware_export import render_product
from can_dbc.project import plan


def generate(work):
    dest = (work / "project/evb_body_demo/generated").resolve()
    if not dest.is_relative_to(ROOT / "outputs") or not dest.is_dir():
        raise ValueError("需要 outputs 下的隔离工程")
    for name, text in render().items():
        (dest / name).write_bytes(text.encode("utf-8"))


def render():
    path = ROOT / "project/evb_body_demo/config/evb_body_demo.json"
    project = plan(json.loads(path.read_text(encoding="utf-8")), path.parent)
    if project.hardware_profile != "evb_body_demo" or project.channels != [0, 1]:
        raise ValueError("仅支持双路 Body Demo")
    if "nm" not in project.sources[0]["stack"]:
        raise ValueError("缺少 CAN0 NM 台架配置")
    return render_product(project)


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
