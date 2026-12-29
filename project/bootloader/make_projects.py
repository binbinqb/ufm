"""Regenerate the two isolated Keil projects; never reconfigure the main products."""
from copy import deepcopy
from pathlib import Path
from xml.etree import ElementTree as ET
import os

ROOT = Path(__file__).resolve().parents[2]
BOOT = ROOT / "project/bootloader"
BASE = ROOT / "templates/cvm0146-uv5/Project.uvprojx"
CPU = ROOT / "src/cpu/cvm0146"
SDK = CPU / "sdk"


def relative(path, directory):
    return os.path.relpath(path, directory).replace("/", "\\")


def sources(app, bench):
    # Mcu_Init binds every public SDK handle. List SDK driver units through the
    # existing EVB manifest; armlink removes all unreferenced functions.
    evb = ET.parse(ROOT / "project/turn_lamp/turn_lamp.uvprojx")
    group = next(g for g in evb.findall(".//Group") if g.findtext("GroupName") == "src/cpu/cvm0146/")
    cpu = [(ROOT / "project/turn_lamp" / x.text.replace("\\", "/")).resolve()
           for x in group.findall("Files/File/FilePath")]
    if app:
        cpu = [src for src in cpu if src.name != "system_cvm0146.c"]
    drivers = [
        "src/boards/cvm0146_evb/board_cfg.c", "src/drivers/time_cm4.c",
        "src/drivers/wdg/wdg_cvm0146.c", "src/drivers/can/can0_cvm0146.c",
        "src/drivers/can_trcv/can_trcv_tja1042.c",
        "src/drivers/gpio/gpio_cvm0146.c", "src/drivers/gpio/gpio_ulp.c",
        "src/lib/sys/sys.c", "src/lib/sys/sys_cvm0146.c", "src/lib/common/ulib.c",
        "src/drivers/led.c", "src/mid/isotp/isotp.c"
    ]
    if app:
        product = [ROOT / "project/app/app_entry.c", ROOT / "project/app/app_diag.c",
                   ROOT / "project/app/boot_version_target.c", BOOT / "evb_link.c", BOOT / "evb_diag.c"]
    else:
        product = [BOOT / f for f in ("boot_entry.c", "boot_target.c", "boot_image.c", "evb_link.c")]
        if bench:
            product.append(BOOT / "boot_protocol.c")
        else:
            product.extend([BOOT / "boot_diag.c", BOOT / "evb_diag.c"])
    product.append(BOOT / "build_version_record.c")
    if not bench:
        product.append(BOOT / "boot_version.c")
        drivers += ["src/mid/uds/stack/uds.c", "src/mid/uds/user/uds_service22.c"]
    return {"Product": product, "UFM": [ROOT / s for s in drivers], "CVM0146 SDK and startup": cpu}


def target(base, directory, name, output, bench=False, app=False):
    t = deepcopy(base)
    def set_(node, value):
        t.find(".//" + node).text = value

    set_("TargetName", name)
    set_("OutputName", output)
    set_("OutputDirectory", ".\\obj\\" + output + "\\")
    set_("ListingPath", ".\\obj\\" + output + "\\")
    set_("CreateHexFile", "1")
    set_("Cads/Optim", "6")  # MDK AC6 Optimize for minimum size (-Oz).
    set_("ScatterFile", relative(BOOT / "evb_slot.sct", directory))
    set_("LDads/useFile", "0")
    set_("LDads/Misc", "--strict --keep=build_version_record.o(.ufm_version)" +
         (" --predefine=-DUFM_APP_SLOT" if app else "") +
         (" --predefine=-DUFM_EVB_FLASH_BENCH=1" if bench else ""))
    start, size = ("0x10000", "0xDF800") if app else ("0x0", "0x10000")
    set_("LDads/TextAddressRange", start)
    for key in ("IROM", "OCR_RVCT4"):
        set_("OnChipMemories/" + key + "/StartAddress", start)
        set_("OnChipMemories/" + key + "/Size", size)
    set_("Cpu", f'IRAM(0x20000000,0xF000) IRAM2(0x1FFF0000,0x10000) IROM({start},{size}) '
                'CPUTYPE("Cortex-M4") FPU2 CLOCK(120000000) ELITTLE')
    defines = "STACK_SIZE=0x800,HEAP_SIZE=0x100,HSE_VALUE=16000000,LSE_VALUE=32768,CORE_MHZ=120,MCU_CVM0146FMLQ,START_FROM_FLASH"
    if bench:
        defines += ",UFM_EVB_FLASH_BENCH=1"
    else:
        # Match the original EVB receive/reply capacity in every UDS translation
        # unit. Production products outside these projects keep their defaults.
        defines += ",UDS_MAX_PAYLOAD_SIZE=258,UDS_RSP_LEN_MAX=8"
    includes = [directory / "obj" / output, BOOT / "config", BOOT, ROOT, ROOT / "src/include", ROOT / "src/include/pt-1.4",
                ROOT / "src/boards/cvm0146_evb", CPU, SDK, SDK / "reg", ROOT / "src/lib/uv5",
                ROOT / "src/lib/common", ROOT / "src/lib/sys", ROOT / "src/mid/isotp",
                ROOT / "src/mid/uds/stack", ROOT / "src/mid/uds/user"]
    for compiler in ("Cads", "Aads"):
        set_(compiler + "/VariousControls/Define", defines)
        set_(compiler + "/VariousControls/IncludePath", ";".join(relative(p, directory) for p in includes))
    for action in ("BeforeCompile", "BeforeMake", "AfterMake"):
        for n in t.findall(".//" + action + "/*"):
            n.text = "0" if n.tag.startswith("RunUserProg") else None
    hook = relative(BOOT / "build_hooks.py", directory)
    set_("BeforeMake/RunUserProg1", "1")
    set_("BeforeMake/UserProg1Name", f'py -3 "{hook}" before {output} --compiler-include "$J"')
    if not bench:
        set_("AfterMake/RunUserProg1", "1")
        set_("AfterMake/UserProg1Name", f'py -3 "{hook}" after {output} --compiler-include "$J"')
        set_("AfterMake/nStopA1X", "2")
    set_("BeforeMake/nStopB1X", "2")
    groups = t.find("Groups")
    groups.clear()
    for group_name, files in sources(app, bench).items():
        group = ET.SubElement(groups, "Group")
        ET.SubElement(group, "GroupName").text = group_name
        elements = ET.SubElement(group, "Files")
        for src in files:
            if not src.is_file():
                raise FileNotFoundError(src)
            item = ET.SubElement(elements, "File")
            ET.SubElement(item, "FileName").text = src.name
            ET.SubElement(item, "FileType").text = "2" if src.suffix == ".S" else "1"
            ET.SubElement(item, "FilePath").text = relative(src, directory)
    return t


def generate(directory, configurations):
    tree = ET.parse(BASE)
    targets = tree.find("Targets")
    base = targets.find("Target")
    targets.remove(base)
    for cfg in configurations:
        targets.append(target(base, directory, **cfg))
    ET.indent(tree, space="  ")
    tree.write(directory / (directory.name + ".uvprojx"), encoding="utf-8", xml_declaration=True)


if __name__ == "__main__":
    generate(BOOT, [dict(name="Boot read-only", output="bootloader"),
                    dict(name="Engineering only - PFlash", output="boot_bench", bench=True)])
    generate(ROOT / "project/app", [dict(name="APP via Boot", output="app", app=True)])
