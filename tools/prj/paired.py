"""CVM0146 配套模板 v2 的平台约束。独立工程和 v1 不使用这些选源。"""
from pathlib import Path
import json

REQUIRED = ("gpio", "time", "can0")
ROLES = {"cvm0146_app": "app", "cvm0146_bootloader": "bootloader"}


def active(identity):
    return identity.get("template") in ROLES and identity.get("template_version") in (2, 3, 4)


def options(catalog):
    return [catalog[k]["option"] for k in REQUIRED]


def resolve(root, role, catalog, values):
    import modules
    # 只有三项已适配 EVB 绑定。其余模块继续遵循原来的角色约束。
    adjusted = dict(catalog)
    for key in REQUIRED:
        if values.get(catalog[key]["option"]) != "1":
            raise ValueError("配套工程缺少必选模块 " + key)
        adjusted[key] = dict(catalog[key], forbidden_roles=[])
    result = modules.resolve(values, adjusted, role, root)
    values.update(CONFIG_DRIVER_GPIO="1", CONFIG_BOARD_ERP="0", CONFIG_BOARD_NAME='"CVM0146-EVB"',
                  CONFIG_IWDG_INTERVAL="4000", CONFIG_TARGET_HEX="1", CONFIG_SYS_LINE_SIZE="16")
    return result


def add_inputs(root, role, groups, search, defines, version=2):
    target = ROLES[role]
    spec = json.loads((root / "tools/prj/catalog/cvm0146/paired.json").read_bytes())
    if version >= 4:
        # Product-owned board sources are registered in project.json, not injected.
        for key in ("drivers", "diagnostics", "app", "includes"):
            spec[key] = [path for path in spec[key]
                         if not path.startswith("src/boards/cvm0146_evb")]
    sdk = set(spec["sdk"])
    groups["UFM Drivers"] = [path for path in groups["UFM Drivers"] if path[6:] not in sdk]
    business = "src"
    if version >= 3:
        business = target
    diagnostics = [path for path in groups["Application"] if path.startswith(business + "/diag/")]
    groups["Application"] = [path for path in groups["Application"] if path not in diagnostics]
    groups["Diagnostics"] = diagnostics
    for group, paths in [
        ("UFM Drivers", spec["drivers"]), ("CVM0146 SDK", spec["sdk"]),
        ("Diagnostics", spec["diagnostics"]), ("UFM Core", spec["common"])
    ]:
        groups.setdefault(group, []).extend("../../" + path for path in paths)
    if target == "app":
        groups["Diagnostics"].extend("../../" + path for path in spec["app"])
        defines.extend(["UDS_MAX_PAYLOAD_SIZE=258", "UDS_RSP_LEN_MAX=8"])
    else:
        # Preserve the tested Boot transport behavior: a busy TX mailbox fails
        # the programming link instead of using the read-only reply retry path.
        if version < 4:
            defines.append("UFM_EVB_FLASH_BENCH=1")
        defines.extend(["UDS_MAX_PAYLOAD_SIZE=258", "UDS_RSP_LEN_MAX=8"])
        groups["Diagnostics"].extend("../../" + path for path in spec["bootloader"])
        groups["Boot Upgrade"] = [p for p in groups["Application"] if p.startswith(business + "/upgrade/")]
        groups["Application"] = [p for p in groups["Application"] if p not in groups["Boot Upgrade"]]
    seen = set()
    for paths in groups.values():
        for path in paths:
            stem = Path(path).stem.lower()
            if stem in seen:
                raise ValueError("编译对象重名 " + path)
            seen.add(stem)
            if path.startswith("../../"):
                src = (root / path[6:]).resolve()
                if not src.is_relative_to(root / "src") or not src.is_file():
                    raise ValueError("共享源码不存在或越界 " + path)
    output = "obj/" + target
    if version >= 3:
        output = "build/obj"
    search.insert(0, output)
    search.extend(["../.."] + ["../../" + path for path in spec["includes"]])


def configure(target, role):
    """工程名保留在原始输出和调试信息里。编译能力只来自模板。"""
    kind = ROLES[role]
    for field in ("OutputDirectory", "ListingPath"):
        target.find(".//" + field).text = ".\\obj\\" + kind + "\\"
    target.find(".//Cads/Optim").text = "6"
    target.find(".//CreateHexFile").text = "1"
    target.find(".//LDads/useFile").text = "0"
    linker_options = target.find(".//LDads/Misc")
    existing = linker_options.text or ""
    linker_options.text = (existing + " --strict --keep=build_version_record.o(.ufm_version)").strip()
    for action, stage, flag in [("BeforeMake", "before", "B"), ("AfterMake", "after", "A")]:
        hook = target.find(".//" + action)
        hook.find("RunUserProg1").text = "1"
        hook.find("UserProg1Name").text = (
            f'py -3 -B "../../tools/prj/build/build_hooks.py" {stage} {kind} --compiler-include "$J"')
        hook.find("nStop" + flag + "1X").text = "2"
