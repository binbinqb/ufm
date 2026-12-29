"""PRJ-01 独立工程。预览不写文件，创建与刷新使用相同的生成计划。"""
import hashlib
import json
from pathlib import Path
import re
import tempfile

import keil


MANIFEST = "generated/prj/manifest.json"
CONFIG = "config/project.config"
BOARD = "config/board.json"
SEEDS = ["README.md", "board/board.c", "board/board.h", "src/main.c", BOARD]
OUTPUTS = ["generated/ulp/config.h", "linker/cvm0146.sct"]


def digest(data):
    return hashlib.sha256(data).hexdigest()


def encode_json(value):
    return (json.dumps(value, ensure_ascii=False, indent=2) + "\n").encode()


def read_json(data):
    value = json.loads(data.decode("utf-8-sig"))
    if not isinstance(value, dict):
        raise ValueError("JSON 顶层必须为对象")
    return value


def check_name(name):
    if not isinstance(name, str) or not re.fullmatch("[A-Za-z][A-Za-z0-9_]{0,47}", name):
        raise ValueError("工程名以字母开头，限 48 位英文字母、数字或下划线")
    if re.fullmatch("CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9]", name.upper()):
        raise ValueError("该名称由 Windows 保留")


def local_path(base, relative):
    # 路径来自清单，既要限制目录，也要防止指向其他产品的链接。
    path = base
    for part in relative.split("/"):
        if not re.fullmatch("[A-Za-z0-9_.-]+", part) or part.endswith("."):
            raise ValueError("无效相对路径 " + relative)
        path = path / part
        if path.is_symlink() or path.is_junction():
            raise ValueError("请移除路径中的链接 " + str(path))
    return path


def settings(data, defaults):
    values = {}
    for line in data.decode("utf-8-sig").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        key, sep, value = line.partition("=")
        if not sep or key in values:
            raise ValueError("配置行错误或重复 " + line)
        values[key] = value
    # 首版只允许调整栈堆，不能假装已启用未接入的外设。
    for key in ["CONFIG_STACK_SIZE", "CONFIG_HEAP_SIZE"]:
        value = values.get(key, "")
        if not re.fullmatch("0x[0-9A-Fa-f]{1,8}", value):
            raise ValueError(key + " 需要 0x 开头的十六进制字节数")
    fixed = dict(line.split("=", 1) for line in defaults.splitlines() if line)
    for key in ["CONFIG_STACK_SIZE", "CONFIG_HEAP_SIZE"]:
        fixed[key] = values[key]
    if values != fixed:
        raise ValueError("最小工程只支持修改 CONFIG_STACK_SIZE 和 CONFIG_HEAP_SIZE")
    return fixed


def header(values):
    lines = ["/**", " * @file    config.h", " * @brief   Standalone CVM0146 configuration.",
             " * @note    Generated from config/project.config. Sizes are in bytes.",
             " * @author  UFM project generator", " * @date    2026-12-29", " */", "#pragma once"]
    for key, value in values.items():
        if value == "y":
            value = "1"
        lines.append("#define " + key + " " + value)
    return ("\n".join(lines) + "\n").encode()


def check_sources(folder, sources, includes, seeds):
    if not isinstance(sources, list) or not isinstance(includes, list):
        raise ValueError("sources 和 include_dirs 需要填写路径列表")
    seen = {"startup", "startup_m014x", "system_cvm0146"}
    for path in sources:
        if not isinstance(path, str) or not path.startswith(("src/", "board/")) or not path.endswith(".c"):
            raise ValueError("业务源文件只能是 src 或 board 下的 .c 文件")
        source = local_path(folder, path)
        if source.stem.lower() in seen:
            raise ValueError("目标文件重名 " + path)
        seen.add(source.stem.lower())
        if path not in seeds and not source.is_file():
            raise ValueError("找不到源文件 " + path)
    for path in includes:
        if not isinstance(path, str) or path.split("/")[0] not in ("src", "board"):
            raise ValueError("包含目录仅限 src 和 board")
        directory = local_path(folder, path)
        if not directory.is_dir() and not (seeds and path in ("src", "board")):
            raise ValueError("找不到包含目录 " + path)


def load_product(folder, template, model, default, mode):
    name = folder.name
    identity = {"schema": 1, "name": name, "template": model["id"],
                "template_version": model["version"], "board": model["board"],
                "layout": model["layout"], "config": CONFIG, "board_config": BOARD}
    seeds = {}
    if mode == "new":
        if folder.exists():
            raise ValueError("工程目录已存在，请换名或打开标准工程")
        project = dict(identity, sources=model["sources"], include_dirs=model["include_dirs"])
        seeds["project.json"] = encode_json(project)
        seeds[CONFIG] = default.encode()
        seeds[".gitignore"] = (template / "gitignore.in").read_bytes()
        for path in SEEDS:
            seeds[path] = (template / path).read_bytes().replace(b"@NAME@", name.encode())
        config_data = seeds[CONFIG]
        board_data = seeds[BOARD]
    else:
        project = read_json(local_path(folder, "project.json").read_bytes())
        if set(project) != set(identity) | {"sources", "include_dirs"}:
            raise ValueError("工程清单字段不符合 PRJ-01")
        for key, value in identity.items():
            if project[key] != value:
                raise ValueError("工程身份或模板版本不符 " + key)
        config_data = local_path(folder, CONFIG).read_bytes()
        board_data = local_path(folder, BOARD).read_bytes()
        if not local_path(folder, "board/board.h").is_file():
            raise ValueError("缺少 board/board.h，请手工恢复")

    if read_json(board_data) != {"board": model["board"], "pins": []}:
        raise ValueError("本阶段只支持 CVM0146 EVB 空引脚配置")
    values = settings(config_data, default)
    sources = project["sources"]
    includes = project["include_dirs"]
    check_sources(folder, sources, includes, seeds)
    if not set(model["sources"]).issubset(sources) or not set(model["include_dirs"]).issubset(includes):
        raise ValueError("请保留模板入口、板级文件和包含目录")

    return project, seeds, values


def compile_inputs(root, platform, project, values):
    cpu = platform["source"]
    sources = project["sources"]
    includes = project["include_dirs"]
    prefix = "../../" + cpu + "/"
    groups = {"Application": [], "Board": [], "UFM Core": [], "CVM0146 Startup": []}
    for path in sources:
        if path.startswith("board/"):
            groups["Board"].append(path)
        else:
            groups["Application"].append(path)
    for key, title in [("system", "UFM Core"), ("startup", "CVM0146 Startup")]:
        for path in platform[key]:
            if not (root / cpu / path).is_file():
                raise ValueError("缺少平台文件 " + path)
            groups[title].append(prefix + path)
    search = ["generated"] + includes + [prefix + p for p in platform["includes"]]
    defines = list(platform["defines"])
    for key in ["CORE_MHZ", "HSE_VALUE", "LSE_VALUE", "STACK_SIZE", "HEAP_SIZE"]:
        defines.append(key + "=" + values["CONFIG_" + key])

    return groups, search, defines


def make_plan(root, name, mode):
    check_name(name)
    if mode not in ("new", "refresh"):
        raise ValueError("无效操作")
    folder = local_path(root, "project/" + name)
    template = root / "templates/cvm0146"
    common = root / "templates/common/cvm0146"
    platform = read_json((root / "tools/prj/catalog/cvm0146/platform.json").read_bytes())
    model = read_json((template / "template.json").read_bytes())
    default = (template / "default.config").read_text(encoding="utf-8")
    project, seeds, values = load_product(folder, template, model, default, mode)
    groups, search, defines = compile_inputs(root, platform, project, values)
    stack = int(values["CONFIG_STACK_SIZE"], 16)
    heap = int(values["CONFIG_HEAP_SIZE"], 16)
    xml = (common / "Project.uvprojx.in").read_text(encoding="utf-8")
    sct = (template / "linker/cvm0146.sct.in").read_text(encoding="utf-8")
    files = {OUTPUTS[0]: header(values),
             OUTPUTS[1]: keil.scatter(sct, stack, heap).encode(),
             name + ".uvprojx": keil.render(xml, name, groups, search, defines).encode()}
    hashes = {p: digest(data) for p, data in files.items()}
    previous = {}
    if mode == "refresh":
        previous = read_json(local_path(folder, MANIFEST).read_bytes())
        if set(previous) != set(hashes):
            raise ValueError("生成清单不完整，请检查工程来源")
    files[MANIFEST] = encode_json(hashes)
    changes = {}
    for path, data in files.items():
        target = local_path(folder, path)
        if target.exists():
            old = target.read_bytes()
            if path != MANIFEST and previous.get(path) != digest(old):
                raise ValueError("检测到手工修改，已停止覆盖 " + path)
            if old == data:
                continue
        changes[path] = data
    return {"folder": folder, "seeds": seeds, "files": files, "changes": changes,
            "previous": previous,
            "groups": groups, "stack": stack, "heap": heap}


def generate_project(plan):
    folder = plan["folder"]
    if not plan["seeds"] and not plan["changes"]:
        return
    folder.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder.parent, prefix=".prj-") as work:
        candidate = Path(work) / "candidate"
        for path, data in {**plan["seeds"], **plan["changes"]}.items():
            dest = candidate / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
        if plan["seeds"]:
            if folder.exists():
                raise ValueError("工程已存在")
            candidate.rename(folder)
            return

        # 只替换本工具负责的文件，清单最后更新。异常时逆序恢复。
        saved = {}
        try:
            for path in plan["changes"]:
                target = local_path(folder, path)
                target.parent.mkdir(parents=True, exist_ok=True)
                backup = Path(work) / str(len(saved))
                if target.exists():
                    old = target.read_bytes()
                    if path != MANIFEST and digest(old) != plan["previous"][path]:
                        raise OSError("文件已变化，请重新预览 " + path)
                    backup.write_bytes(old)
                (candidate / path).replace(target)
                saved[target] = backup
        except OSError:
            for target, backup in reversed(saved.items()):
                if backup.exists():
                    backup.replace(target)
                else:
                    target.unlink(missing_ok=True)
            raise
