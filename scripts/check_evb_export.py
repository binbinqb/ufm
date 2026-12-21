"""检查 CVM0146 EVB 的独立 Keil 工程。只读，不运行工程中的命令。"""
import argparse
import hashlib
from pathlib import Path
import xml.etree.ElementTree as ET


def check_manifest(root):
    """逐项检查打包时记录的输入，允许 Keil 另行生成编译产物。"""
    manifest = root / "SOURCE_SHA256.txt"
    seen = set()
    for line in manifest.read_text(encoding="utf-8-sig").splitlines():
        digest, _, name = line.partition(" ")
        path = (root / name.strip()).resolve()
        if not path.is_relative_to(root) or path in seen:
            raise ValueError(f"清单路径越界或重复 {name}")
        if not path.is_file():
            raise ValueError(f"清单缺件 {name}")
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest.lower():
            raise ValueError(f"文件摘要不一致 {name}")
        seen.add(path)
    if root / "build/project.uvprojx" not in seen:
        raise ValueError("源码清单未包含工程文件")
    return len(seen)


def check_export(root, reference=None):
    root = root.resolve()
    build = root / "build"
    project = ET.parse(build / "project.uvprojx")

    def resolve(name):
        path = (build / name.replace("\\", "/")).resolve()
        if not path.is_relative_to(root):
            raise ValueError(f"工程引用了包外路径 {name}")
        return path

    for tag in ("RunUserProg1", "RunUserProg2"):
        if any((node.text or "").strip() == "1" for node in project.iter(tag)):
            raise ValueError("独立工程仍启用了外部构建命令")

    sources = [resolve(node.text) for node in project.iter("FilePath")]
    if not sources or len(sources) != len(set(sources)):
        raise ValueError("工程清单为空或包含重复文件")
    bindings = [p for p in sources if p.name == "dbc_bindings.c"]
    if bindings != [root / "src/tasks/cvm0146_evb/generated/dbc_bindings.c"]:
        raise ValueError("EVB 工程必须且只能选择一套 EVB 绑定")

    headers = build / "ulp/config.h"
    if not any(node.text for node in project.iter("IncludePath")):
        raise ValueError("未配置头文件搜索路径")
    for node in project.iter("IncludePath"):
        if not node.text:
            continue
        folders = [resolve(s) for s in node.text.split(";") if s]
        for folder in folders:
            if not folder.is_dir():
                raise ValueError(f"缺少头文件目录 {folder}")
        candidates = [p / "ulp/config.h" for p in folders if (p / "ulp/config.h").is_file()]
        if set(candidates) != {headers}:
            raise ValueError(f"配置头缺失或存在歧义 {candidates}")

    scatter = project.findtext(".//ScatterFile")
    if not scatter:
        raise ValueError("未指定链接脚本")
    files = sources + [resolve(scatter), headers, root / "version.h"]
    files.extend((root / "src").rglob("*.h"))
    for path in files:
        if not path.is_file():
            raise ValueError(f"交付缺件 {path}")
        if reference:
            original = reference / path.relative_to(root)
            if path.read_bytes() != original.read_bytes():
                raise ValueError(f"与本批编译输入不一致 {path}")

    if (root / "autoconfig.h").is_file() and (root / "autoconfig.h").read_bytes() != headers.read_bytes():
        raise ValueError("autoconfig.h 与工程配置不同")
    config = headers.read_text(encoding="utf-8").splitlines()
    for flag in ("CPU_CVM0146", "TASK_CVM0146_EVB", "CANIF", "DBC", "EVB_RTE"):
        if f"#define CONFIG_{flag} 1" not in config:
            raise ValueError(f"缺少 EVB 配置 {flag}")
    return len(sources)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--manifest", action="store_true", help="同时核对包内 SOURCE_SHA256.txt")
    parser.add_argument("--reference", type=Path, help="同一批次已编译的工程根目录")
    args = parser.parse_args()
    if args.manifest:
        checked = check_manifest(args.root.resolve())
        print(f"源码清单检查通过，共 {checked} 个文件")
    count = check_export(args.root, args.reference)
    print(f"EVB 独立工程检查通过，共 {count} 个工程文件条目")
