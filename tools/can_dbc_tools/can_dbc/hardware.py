"""Read-only CVM0146 mailbox planning. No product files are generated here."""
from pathlib import Path
import re

from .project import number, plan


ROOT = Path(__file__).resolve().parents[3]
EVB = ROOT / "src/tasks/cvm0146_evb"
PRODUCT_B = ROOT / "tools/can_dbc_tools/tests/product_b/project.json"


def _diagnostics(path, mode):
    if mode not in ("auto", "evb", "off"):
        raise ValueError("未知诊断配置")
    if mode == "off":
        return []
    if mode == "auto":
        if path == EVB / "config/cvm0146_evb.json":
            preset = (ROOT / "configs/cvm0146.config").read_text(encoding="utf-8")
            if "CONFIG_UDS=y" not in preset.splitlines():
                return []
        elif path != PRODUCT_B:
            return []

    header = (EVB / "canif_cfg.h").read_text(encoding="utf-8")
    rows = []
    for name, direction in (("DIAG_FUNC", "rx"), ("DIAG_PHYS", "rx"), ("DIAG_RESP", "tx")):
        values = re.findall(rf"(?m)^#define[ \t]+{name}[ \t]+(0x[0-9a-fA-F]+)[uU]?[ \t]*$", header)
        if len(values) != 1:
            raise ValueError(f"canif_cfg.h 中 {name} 未找到或不唯一")
        identifier = number(int(values[0], 16), name, 0x7ff)
        rows.append(dict(channel=0, name=name, direction=direction, id=identifier,
                         extended=False, dlc="2–8" if direction == "rx" else "≤8",
                         source="UDS · canif_cfg.h", exclusive=True))
    return rows


def _groups(rx, budget):
    # 键为帧格式、逻辑掩码和基值。只有同掩码且仅一位不同的两组才能无损合并。
    groups = {}
    for row in rx:
        mask = 0x1fffffff if row["extended"] else 0x7ff
        groups[row["extended"], mask, row["id"]] = [row]
    while len(groups) > budget:
        before = len(groups)
        for key in sorted(groups, key=lambda k: (-k[1].bit_count(), k[0], k[2], k[1])):
            if key not in groups or groups[key][0]["exclusive"]:
                continue
            extended, mask, base = key
            for bit in range(29 if extended else 11):
                flag = 1 << bit
                if not mask & flag or base & flag:
                    continue
                other = extended, mask, base | flag
                if other in groups and not groups[other][0]["exclusive"]:
                    groups[extended, mask ^ flag, base] = groups.pop(key) + groups.pop(other)
                    break
            if len(groups) <= budget:
                break
        if len(groups) == before:
            break
    return sorted(groups.items(), key=lambda item: (
        not item[1][0]["exclusive"], item[0][0], item[0][2]))


def preview(doc, path, budget=None, uds="auto"):
    """Return a JSON-compatible plan for the current, possibly unsaved project."""
    path = Path(path).resolve()
    return preview_plan(plan(doc, path.parent), path, budget, uds)


def preview_plan(project, path, budget, uds):
    """Trial settings do not modify the product plan."""
    if budget is None:
        budget = project.rx_budget
    if type(budget) is not int or not 1 <= budget <= 16:
        raise ValueError("每路 RX 邮箱预算应为 1～16")
    if uds == "auto" and project.hardware_profile and project.hardware_profile != "standard":
        # 另存后的工程仍沿用产品诊断分支，不依赖文件名。
        uds = "off"
        if project.hardware_profile == "cvm0146_evb":
            uds = "evb"
    return hardware_plan(project, budget, _diagnostics(path, uds))


def hardware_plan(project, budget, diagnostics_rows):
    """Use the same validated DBC plan as the codec and application bindings."""
    rows = list(diagnostics_rows)
    diagnostics = bool(rows)
    for frame in project.frames:
        if frame.direction == "off":
            continue
        msg = frame.msg
        rows.append(dict(channel=frame.channel, name=msg.name, direction=frame.direction,
                         id=msg.frame_id, extended=msg.is_extended_frame, dlc=msg.length,
                         source=project.sources[frame.channel]["dbc"], exclusive=False))
    seen = {}
    for row in rows:
        key = row["channel"], row["extended"], row["id"]
        if key in seen:
            raise ValueError(f"CAN{key[0]} ID 0x{key[2]:X} 冲突：{seen[key]} / {row['name']}")
        seen[key] = row["name"]

    ports = []
    for channel in range(4):
        local = [row for row in rows if row["channel"] == channel]
        rx = [row for row in local if row["direction"] == "rx"]
        tx = [row for row in local if row["direction"] == "tx"]
        rules = _groups(rx, budget)
        valid = len(rules) <= budget
        for mb, ((extended, mask, base), members) in enumerate(rules):
            for row in members:
                row.update(mailbox=mb if valid else None, base=base, mask=mask)
        local.sort(key=lambda r: (r["direction"], r.get("mailbox") or 0,
                                  r["extended"], r["id"]))
        controller = project.sources.get(channel, {}).get("controller")
        ports.append(dict(channel=channel, controller=controller, configured=channel in project.channels or bool(local),
                          rx=len(rx), tx=len(tx), rules=len(rules), rows=local,
                          error="" if valid else f"CAN{channel} 无损分组仍需 {len(rules)} 条，预算 {budget}，未分配 RX 邮箱"))
    return dict(ports=ports, budget=budget, diagnostics=diagnostics,
                valid=not any(port["error"] for port in ports))
