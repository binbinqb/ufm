"""把同一份编译清单写进 Keil 工程和独立链接文件。"""
import xml.etree.ElementTree as ET
from pathlib import PurePosixPath
import paired


def scatter(template, stack, heap):
    # SRAM 上半区从 0x20000000 开始，顶部留给栈，堆在栈下方。
    zi = 0xF000 - stack - heap
    if stack < 0x400 or heap < 8 or zi <= 0 or stack % 8 or heap % 8:
        raise ValueError("栈至少 1 KiB，堆至少 8 字节，均需 8 字节对齐且给 ZI 留出空间")
    text = template.replace("@ZI_SIZE@", hex(zi))
    text = text.replace("@HEAP_BASE@", hex(0x20000000 + zi))
    text = text.replace("@HEAP_SIZE@", hex(heap))
    text = text.replace("@STACK_SIZE@", hex(stack))
    if "@" in text:
        raise ValueError("链接模板存在未填写参数")
    return text


def path_groups(groups):
    """Regroup already-selected translation units; no directory scan or new input."""
    result = {}
    filenames = set()
    for paths in groups.values():
        for path in paths:
            relative = path.removeprefix("../../")
            parts = PurePosixPath(relative).parts
            if not parts:
                raise ValueError("empty source path")
            stem = PurePosixPath(relative).stem.casefold()
            if stem in filenames:
                raise ValueError("duplicate object name: " + path)
            filenames.add(stem)
            parent = "/".join(parts[:-1]) + "/"
            if parts[:2] == ("src", "cpu"):
                rank, title = 0, "/".join(parts[:3]) + "/"
            elif parts[0] == "board":
                rank, title = 1, "board/"
            elif parts[:2] == ("src", "boards"):
                rank, title = 1, parent
            elif parts[:2] in (("src", "drivers"), ("src", "mid"), ("src", "lib")):
                rank = {"drivers": 2, "mid": 3, "lib": 4}[parts[1]]
                title = "/".join(parts[:min(3, len(parts) - 1)]) + "/"
            elif parts[:2] == ("generated", "can"):
                rank, title = 5, parent
            elif parts[0] == "generated":
                rank, title = 5, "/".join(parts[:min(2, len(parts) - 1)]) + "/"
            elif parts[0] in ("app", "bootloader"):
                rank, title = (7, relative) if parts == (parts[0], "main.c") else (6, parent)
            else:
                raise ValueError("unclassified source: " + path)
            result.setdefault((rank, title), []).append(path)
    return {title: result[rank, title] for rank, title in sorted(result)}


def configure_v3(target, role):
    """One target uses separated build/obj and build/artifact paths."""
    for field in ("OutputDirectory", "ListingPath"):
        target.find(".//" + field).text = ".\\build\\obj\\"
    target.find(".//CreateHexFile").text = "1"
    kind = paired.ROLES.get(role, "standalone")
    for action, stage, flag in (("BeforeMake", "before", "B"), ("AfterMake", "after", "A")):
        hook = target.find(".//" + action)
        hook.find("RunUserProg1").text = "1"
        hook.find("UserProg1Name").text = (
            f'py -3 -B "../../tools/prj/build/build_hooks.py" {stage} {kind} --layout v3 --compiler-include "$J"')
        hook.find("nStop" + flag + "1X").text = "2"


def render(template, name, groups, includes, defines, role, start, size, full=False, version=1, debug_update_flash=False):
    root = ET.fromstring(template)
    if len(root.findall("Targets/Target")) != 1:
        raise ValueError("独立工程模板需要一个 Target")
    target = root.find("Targets/Target")
    for field in ["TargetName", ".//OutputName", "Groups", ".//Cads/VariousControls/Define",
                  ".//Cads/VariousControls/IncludePath", ".//Aads/VariousControls/Define",
                  ".//Aads/VariousControls/IncludePath"]:
        if target.find(field) is None:
            raise ValueError("Keil 模板缺少 " + field)
    if target.findtext("uAC6") != "1" or target.findall("Groups/Group"):
        raise ValueError("请选择没有预置源文件的 AC6 模板")
    target.find("TargetName").text = name
    target.find(".//OutputName").text = name
    if role != "cvm0146":
        target.find(".//ScatterFile").text = ".\\linker\\" + role + ".sct"
        target.find(".//TextAddressRange").text = hex(start)
        cpu = target.find(".//Cpu")
        cpu.text = cpu.text.replace("IROM(0x00000000,0x00100000)", f"IROM({start:#010x},{size:#010x})")
        for field in ["IROM", "OCR_RVCT4"]:
            region = target.find(".//" + field)
            region.find("StartAddress").text = hex(start)
            region.find("Size").text = hex(size)
    if full:
        paired.configure(target, role)
    if version >= 3:
        target.find(".//ScatterFile").text = ".\\link\\" + name + ".sct"
        configure_v3(target, role)
        target.find(".//UpdateFlashBeforeDebugging").text = "1" if debug_update_flash else "0"
    for info in root.findall(".//targetInfo"):
        info.set("name", name)
    for item in root.findall(".//LayName"):
        item.text = name
    for section in ["Cads", "Aads"]:
        options = target.find(".//" + section + "/VariousControls")
        options.find("Define").text = ",".join(defines)
        options.find("IncludePath").text = ";".join(includes).replace("/", "\\")
    for title, paths in groups.items():
        group = ET.SubElement(target.find("Groups"), "Group")
        ET.SubElement(group, "GroupName").text = title
        files = ET.SubElement(group, "Files")
        for path in paths:
            entry = ET.SubElement(files, "File")
            ET.SubElement(entry, "FileName").text = path.split("/")[-1]
            file_type = "1"
            if path.endswith(".S"):
                file_type = "2"
            ET.SubElement(entry, "FileType").text = file_type
            ET.SubElement(entry, "FilePath").text = path.replace("/", "\\")
    ET.indent(root)
    return ET.tostring(root, encoding="utf-8", xml_declaration=True).decode() + "\n"
