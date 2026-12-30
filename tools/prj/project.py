"""CVM0146 工程。预览不写文件，创建与刷新使用相同的生成计划。"""
import hashlib
import json
from pathlib import Path
import re
import tempfile

import board
import can
import keil
import kconfig
import modules
import paired


MANIFEST = "generated/prj/manifest.json"
CONFIG = "config/project.config"
BOARD = "config/board.json"
SEEDS = ["README.md", "board/board.c", "board/board.h", "src/main.c", BOARD]
# 起始地址和可用长度同时用于预览、Keil 和链接文件。
LAYOUTS = {
    "cvm0146": (0, 0x100000),
    "cvm0146_bootloader": (0, 0x10000),
    "cvm0146_app": (0x10000, 0xDF800),
}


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


def settings(data, allowed):
    values = kconfig.evaluate(data)
    for key in ["CONFIG_STACK_SIZE", "CONFIG_HEAP_SIZE"]:
        if not re.fullmatch("0x[0-9A-Fa-f]{1,8}", values.get(key, "")):
            raise ValueError(key + " 需要 0x 开头的十六进制字节数")
    # 平台参数来自模板默认值，只有栈堆和已登记模块允许按产品修改。
    editable = set(allowed) | {"CONFIG_STACK_SIZE", "CONFIG_HEAP_SIZE"}
    defaults = kconfig.defaults()
    for key in sorted(values.keys() | defaults.keys()):
        if key not in editable and values.get(key) != defaults.get(key):
            raise ValueError("平台配置不可修改 " + key)
    return values


def header(values, paired_profile=False):
    description = "Standalone CVM0146 configuration."
    if paired_profile:
        description = "CVM0146 paired product build configuration."
    lines = ["/**", " * @file    config.h", " * @brief   " + description,
             " * @note    Generated from config/project.config. Stack/heap sizes are in bytes; CAN queues count frames.",
             " * @author  binbina <qingbinjia@qq.com>", " * @date    2026-12-29", " */", "#pragma once"]
    for key in sorted(values):
        lines.append("#define " + key + " " + values[key])
    return ("\n".join(lines) + "\n").encode()


def check_sources(folder, sources, includes, seeds, business="src"):
    allowed = (business, "board")
    if not isinstance(sources, list) or not isinstance(includes, list):
        raise ValueError("sources 和 include_dirs 需要填写路径列表")
    seen = {"startup", "startup_m014x", "system_cvm0146"}
    for path in sources:
        if not isinstance(path, str) or not path.startswith(tuple(item + "/" for item in allowed)) or not path.endswith(".c"):
            raise ValueError("业务源文件只能位于当前角色业务目录或 board")
        source = local_path(folder, path)
        if source.stem.lower() in seen:
            raise ValueError("目标文件重名 " + path)
        seen.add(source.stem.lower())
        if path not in seeds and not source.is_file():
            raise ValueError("找不到源文件 " + path)
    for path in includes:
        if not isinstance(path, str) or path.split("/")[0] not in allowed:
            raise ValueError("包含目录仅限 src 和 board")
        directory = local_path(folder, path)
        if not directory.is_dir() and not (seeds and any(p.startswith(path + "/") for p in seeds)):
            raise ValueError("找不到包含目录 " + path)


def load_product(folder, template, common, model, default, mode):
    name = folder.name
    identity = {"schema": 1, "name": name, "template": model["id"],
                "template_version": model["version"], "board": model["board"],
                "layout": model["layout"], "config": CONFIG, "board_config": BOARD}
    seeds = {}
    if mode == "new":
        if folder.exists():
            raise ValueError("工程目录已存在，请换名或打开标准工程")
        project = dict(identity, sources=model["sources"], include_dirs=model["include_dirs"])
        if model["version"] >= 3:
            project["debug_update_flash"] = False
        seeds["project.json"] = encode_json(project)
        seeds[CONFIG] = default.encode()
        ignore = "gitignore-v3.in" if model["version"] >= 3 else "gitignore.in"
        seeds[".gitignore"] = (common / ignore).read_bytes()
        seed_paths = SEEDS
        if paired.active(identity) or model["version"] >= 3:
            seed_paths = ["README.md", BOARD] + model["seed_files"]
        for path in seed_paths:
            source = template if path in ("README.md", "src/main.c") or path in model.get("seed_files", []) else common
            seeds[path] = (source / path).read_bytes().replace(b"@NAME@", name.encode())
        config_data = seeds[CONFIG]
        board_data = seeds[BOARD]
    else:
        project = read_json(local_path(folder, "project.json").read_bytes())
        expected_fields = set(identity) | {"sources", "include_dirs"}
        if model["version"] >= 3:
            expected_fields.add("debug_update_flash")
        if set(project) != expected_fields:
            raise ValueError("工程清单字段不符合 PRJ-01")
        for key, value in identity.items():
            if project[key] != value:
                raise ValueError("工程身份或模板版本不符 " + key)
        config_data = local_path(folder, CONFIG).read_bytes()
        board_data = local_path(folder, BOARD).read_bytes()
        if model["version"] >= 3:
            if not local_path(folder, "board/board_bsp.h").is_file():
                raise ValueError("缺少 board/board_bsp.h，请手工恢复")
        elif not paired.active(identity) and not local_path(folder, "board/board.h").is_file():
            raise ValueError("缺少 board/board.h，请手工恢复")

    board_cfg = read_json(board_data)
    if set(board_cfg) != {"board", "pins"} or board_cfg["board"] != model["board"]:
        raise ValueError("board.json 只支持 CVM0146 EVB 与 pins 列表")
    if model["version"] >= 3 and type(project.get("debug_update_flash")) is not bool:
        raise ValueError("debug_update_flash must be boolean")
    sources = project["sources"]
    includes = project["include_dirs"]
    business = "src"
    if model["version"] >= 3:
        business = "bootloader" if model["id"] == "cvm0146_bootloader" else "app"
    check_sources(folder, sources, includes, seeds, business)
    if not set(model["sources"]).issubset(sources) or not set(model["include_dirs"]).issubset(includes):
        raise ValueError("请保留模板入口、板级文件和包含目录")

    return project, seeds, config_data, board_data


def compile_inputs(root, platform, project, values, selected, can_inputs=None):
    cpu = platform["source"]
    sources = project["sources"]
    includes = project["include_dirs"]
    prefix = "../../" + cpu + "/"
    groups = {"Application": [], "Board": [], "UFM Drivers": [], "UFM Core": [], "CVM0146 Startup": []}
    for path in sources:
        if path.startswith("board/"):
            groups["Board"].append(path)
        else:
            groups["Application"].append(path)
    groups["UFM Drivers"] = list(selected["sources"])
    can_inputs = can_inputs or {"sources": [], "includes": []}
    if can_inputs["sources"]:
        groups["CAN & RTE"] = list(can_inputs["sources"])
    for key, title in [("system", "UFM Core"), ("startup", "CVM0146 Startup")]:
        for path in platform[key]:
            if not (root / cpu / path).is_file():
                raise ValueError("缺少平台文件 " + path)
            groups[title].append(prefix + path)
    search = ["generated"] + includes + list(selected["includes"]) + list(can_inputs["includes"]) \
        + [prefix + p for p in platform["includes"]]
    defines = list(platform["defines"])
    for key in ["CORE_MHZ", "HSE_VALUE", "LSE_VALUE", "STACK_SIZE", "HEAP_SIZE"]:
        defines.append(key + "=" + values["CONFIG_" + key])

    return groups, search, defines


def make_plan(root, name, mode, role="cvm0146", enable=None, template_version=None):
    check_name(name)
    if mode not in ("new", "refresh"):
        raise ValueError("无效操作")
    folder = local_path(root, "project/" + name)
    if mode == "refresh":
        identity = read_json(local_path(folder, "project.json").read_bytes())
        role = identity.get("template")
        template_version = identity.get("template_version")
    elif template_version is None:
        template_version = 4 if role in paired.ROLES else 3
    if not isinstance(role, str) or role not in LAYOUTS:
        raise ValueError("未知工程模板")
    if type(template_version) is not int or template_version not in (1, 2, 3, 4):
        raise ValueError("未知工程模板版本")
    if template_version in (2, 4) and role not in paired.ROLES:
        raise ValueError("该角色没有 v2 模板")
    start, size = LAYOUTS[role]
    template = root / "templates" / role
    if template_version > 1:
        template = template / ("v" + str(template_version))
    full = role in paired.ROLES and template_version >= 2
    common = root / "templates/common/cvm0146"
    platform = read_json((root / "tools/prj/catalog/cvm0146/platform.json").read_bytes())
    model = read_json((template / "template.json").read_bytes())
    if model["id"] != role or model["version"] != template_version:
        raise ValueError("模板标识与目录不符")
    if role == "cvm0146_app":
        platform["system"] = []
    default = (common / "default.config").read_text(encoding="utf-8")
    catalog = modules.load_modules()
    project, seeds, config_data, board_data = load_product(folder, template, common, model, default, mode)
    entries, problems = board.check_pins(read_json(board_data)["pins"], board.load_catalog())
    if problems:
        raise ValueError("；".join(problems))
    if full and entries:
        raise ValueError("配套工程使用固定 EVB 引脚，不能额外分配引脚")
    if full and mode == "new":
        enable = sorted(set(enable or []) | set(paired.options(catalog)))
    if mode == "new" and enable is not None:
        config_data = kconfig.apply_options(config_data, enable, modules.options(catalog))
        seeds[CONFIG] = config_data
    values = settings(config_data, modules.options(catalog))
    if full:
        selected = paired.resolve(root, role, catalog, values)
    else:
        selected = modules.resolve(values, catalog, role, root)
    if selected["problems"]:
        raise ValueError("；".join(selected["problems"]))
    can_inputs = can.collect(root, folder, values)
    groups, search, defines = compile_inputs(root, platform, project, values, selected, can_inputs)
    if full:
        paired.add_inputs(root, role, groups, search, defines, template_version)
    if template_version >= 3:
        if not full:
            search.insert(0, "build/obj")
        groups = keil.path_groups(groups)
    stack = int(values["CONFIG_STACK_SIZE"], 16)
    heap = int(values["CONFIG_HEAP_SIZE"], 16)
    xml = (common / "Project.uvprojx.in").read_text(encoding="utf-8")
    if template_version >= 3:
        linker = "link/" + name + ".sct"
        source_linker = "link/" + role + ".sct.in"
    else:
        linker = "linker/" + role + ".sct"
        source_linker = linker + ".in"
    sct = (template / source_linker).read_text(encoding="utf-8")
    sct = sct.replace("@BASE@", hex(start)).replace("@SIZE@", hex(size))
    files = {"generated/ulp/config.h": header(values, full),
             linker: keil.scatter(sct, stack, heap).encode(),
             name + ".uvprojx": keil.render(xml, name, groups, search, defines, role, start, size, full, template_version,
                                           project.get("debug_update_flash", False)).encode()}
    if entries:
        files[board.HEADER] = board.render_header(entries, name)
    hashes = {p: digest(data) for p, data in files.items()}
    previous = {}
    if mode == "refresh":
        previous = read_json(local_path(folder, MANIFEST).read_bytes())
        required = {"generated/ulp/config.h", linker, name + ".uvprojx"}
        if not required.issubset(previous) or not set(previous).issubset(set(hashes) | {board.HEADER}):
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
    if not entries and board.HEADER in previous:
        target = local_path(folder, board.HEADER)
        if target.exists():
            if digest(target.read_bytes()) != previous[board.HEADER]:
                raise ValueError("检测到手工修改，已停止覆盖 " + board.HEADER)
            changes[board.HEADER] = None
    return {"paired": full, "role": role, "version": template_version, "start": start, "size": size, "folder": folder, "seeds": seeds, "files": files, "changes": changes,
            "previous": previous, "modules": selected["enabled"], "pins": entries,
            "can_files": can_inputs["files"], "can_digest": can_inputs["digest"],
            "groups": groups, "stack": stack, "heap": heap}


def generate_project(plan):
    folder = plan["folder"]
    if not plan["seeds"] and not plan["changes"]:
        return
    folder.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder.parent, prefix=".prj-") as work:
        candidate = Path(work) / "candidate"
        for path, data in {**plan["seeds"], **plan["changes"]}.items():
            if data is None:
                continue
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
                data = plan["changes"][path]
                if data is None:
                    target.unlink()
                else:
                    (candidate / path).replace(target)
                saved[target] = backup
        except OSError:
            for target, backup in reversed(saved.items()):
                if backup.exists():
                    backup.replace(target)
                else:
                    target.unlink(missing_ok=True)
            raise
