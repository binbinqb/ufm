"""从隔离工作副本的 make prj 结果更新产品工程，不导入个人调试配置。"""
from pathlib import Path
import argparse
import ntpath
import sys
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
from platform_config import (read_header, check_header_platform, check_header_clock,
                             check_keil_target)


def relative(path):
    # 原工程在 build/，新工程在 project/evb_body_demo/。
    source = ntpath.normpath(ntpath.join("build", path))
    if source == "build":
        return "generated"
    return ntpath.relpath(source, "project/evb_body_demo")


def refresh(build):
    product = Path(__file__).resolve().parent
    header_path = build / "ulp/config.h"
    header = header_path.read_bytes()
    values, duplicates = read_header(header_path)
    check_header_platform(values, duplicates, "CONFIG_TASK_EVB_BODY_DEMO")
    memory_sizes = check_header_clock(values, duplicates)
    tree = ET.parse(build / "project.uvprojx")
    check_keil_target(tree, memory_sizes)
    for item in tree.findall(".//FilePath"):
        item.text = relative(item.text)
        if not (product / item.text.replace("\\", "/")).is_file():
            raise FileNotFoundError(item.text)
    for item in tree.findall(".//IncludePath"):
        if item.text:
            item.text = ";".join(relative(p) for p in item.text.split(";") if p)
    tree.find(".//TargetName").text = "EVB Body Demo"
    tree.find(".//OutputName").text = "evb_body_demo"
    tree.find(".//ScatterFile").text = r"..\..\templates\cvm0146-uv5\CVM0146_flash.sct"
    # 此产品不使用 Shell 或 UDS 版本信息，不写仓库根目录的 version.h。
    tree.find(".//BeforeMake/RunUserProg1").text = "0"
    tree.find(".//BeforeMake/UserProg1Name").text = None
    config = product / "generated/ulp/config.h"
    config.parent.mkdir(exist_ok=True)
    config.write_bytes(header)
    tree.write(product / "evb_body_demo.uvprojx", encoding="utf-8", xml_declaration=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    refresh(parser.parse_args().build)
