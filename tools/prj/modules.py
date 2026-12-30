"""按已生效的 Kconfig 取值汇总模块编译输入。"""
import json
from pathlib import Path


CATALOG = Path(__file__).resolve().parent / "catalog"
ROOT_PREFIX = "../../"


def load_modules():
    return json.loads((CATALOG / "modules.json").read_text(encoding="utf-8"))


def options(modules):
    return [item["option"] for item in modules.values()]


def resolve(values, modules, role, root):
    enabled = []
    sources = []
    includes = []
    problems = []
    for key, item in modules.items():
        if values.get(item["option"]) != "1":
            continue
        if role in item.get("forbidden_roles", []):
            problems.append("模块 " + key + " 不支持模板 " + role)
            continue
        enabled.append(key)
        for need in item.get("needs", []):
            if need not in modules:
                problems.append("模块 " + key + " 依赖未登记的 " + need)
            elif values.get(modules[need]["option"]) != "1":
                problems.append("模块 " + key + " 需要 " + need)
        for path in item["sources"]:
            if not path.startswith("src/") or not path.endswith(".c"):
                problems.append("模块源码路径无效 " + path)
            elif not (root / path).is_file():
                problems.append("缺少模块源文件 " + path)
            elif ROOT_PREFIX + path not in sources:
                sources.append(ROOT_PREFIX + path)
        for path in item["includes"]:
            if not path.startswith("src/"):
                problems.append("模块包含目录无效 " + path)
            elif not (root / path).is_dir():
                problems.append("缺少模块包含目录 " + path)
            elif ROOT_PREFIX + path not in includes:
                includes.append(ROOT_PREFIX + path)
    return {"enabled": enabled, "sources": sources, "includes": includes, "problems": problems}
