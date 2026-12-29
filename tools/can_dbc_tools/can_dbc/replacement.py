"""Compare two matrices without changing a project or generating files on disk."""
from collections import defaultdict
from copy import deepcopy
from hashlib import sha256
import json
from pathlib import Path

from .generator import render
from .mapping import load_bindings
from .project import plan, read_dbc


def _affected(mapping, channel):
    """Index business owners by wire field, including explicit TX raw producers."""
    owners = defaultdict(set)
    by_app = {}
    for item in mapping.get("signals", ()):
        if item["channel"] == channel:
            key = (item["message"], item["signal"])
            by_app[item["name"]] = key
            owners[key].add("APP: " + item["name"])
    for name, group in mapping.get("_groups", {}).items():
        keys = {by_app[member] for member in group["members"] if member in by_app}
        label = "group: " + name
        if group.get("producer"):
            label += " / " + group["producer"]
        for key in keys:
            owners[key].add(label)
        for message in {key[0] for key in keys}:
            for field in mapping.get("tx_group_raw", {}).get(name, ()):
                owners[message, field].add(label + " / raw: " + field)
    for (message, _), labels in list(owners.items()):
        owners[message, None].update(labels)
    return owners


def _facts(db, node, overrides):
    """Key facts by original message/signal name, never by mutable CAN ID or bit offset."""
    result = {}
    for msg in db.messages:
        opt = overrides.get(msg.name, {})
        direction = "off"
        if node in msg.senders:
            direction = "tx"
        elif node in msg.receivers:
            direction = "rx"
        result[msg.name, None] = {
            "wire": {"frame_id": hex(msg.frame_id), "extended": msg.is_extended_frame,
                     "dlc": msg.length},
            "contract": {"senders": sorted(msg.senders), "dbc_direction": direction,
                         "direction": opt.get("direction", direction),
                         "dbc_period_ms": msg.cycle_time or 0,
                         "period_ms": opt.get("period_ms", msg.cycle_time or 0)},
        }
        for key in ("request_latest", "alternate_period_ms"):
            if key in opt:
                result[msg.name, None]["contract"][key] = opt[key]
        for sig in msg.signals:
            choices = {str(n): str(label) for n, label in sorted((sig.choices or {}).items())}
            result[msg.name, sig.name] = {
                "wire": {"start": sig.start, "byte_order": sig.byte_order},
                "contract": {"length": sig.length, "signed": sig.is_signed, "float": sig.is_float,
                             "scale": sig.scale, "offset": sig.offset, "unit": sig.unit or "",
                             "minimum": sig.minimum, "maximum": sig.maximum, "choices": choices,
                             "raw_initial": sig.raw_initial, "raw_invalid": sig.raw_invalid,
                             "receivers": sorted(sig.receivers)},
            }
    return result


def _display(value):
    # JavaScript numbers cannot distinguish adjacent 64-bit integers.
    if isinstance(value, int) and abs(value) > (1 << 53) - 1:
        return str(value)
    return value


def _changes(old, new, owners):
    changes = []
    for key in sorted(old.keys() | new.keys(), key=lambda key: (key[0], key[1] or "")):
        subject = ".".join(part for part in key if part is not None)
        affected = sorted(owners.get(key, ()))
        if key not in old or key not in new:
            changes.append(dict(subject=subject, field="presence", category="contract",
                                before=key in old, after=key in new, affected=affected))
            continue
        for category, fields in old[key].items():
            for field, before in fields.items():
                after = new[key][category][field]
                if before != after:
                    changes.append(dict(subject=subject, field=field, category=category,
                                        before=_display(before), after=_display(after), affected=affected))
    return changes


def _fingerprint(paths, doc, draft, identity):
    """Tie a review to this project, its in-memory edits and the exact matrix/model bytes."""
    inputs = [(str(p), sha256(p.read_bytes()).hexdigest()) for p in sorted(paths)]
    payload = json.dumps([identity, inputs, doc, draft], sort_keys=True, ensure_ascii=True)
    return sha256(payload.encode("ascii")).hexdigest(), dict(inputs)[identity[-1]]


def audit(project_path, doc, draft, index, path):
    base = project_path.parent
    bus = doc["buses"][index]
    old = (base / bus["dbc"]).resolve()
    new = Path(path).resolve()
    channel = bus["channel"]
    result = dict(channel=channel, node=bus["node"], oldPath=str(old), path=str(new),
                  samePath=old == new, changes=[], errors=[], requiresMappingReview=False, token="")
    try:
        inputs = {(base / item["dbc"]).resolve() for item in doc["buses"]} | {new}
        mapping = {}
        if doc.get("app_bindings"):
            bindings = (base / doc["app_bindings"]).resolve()
            inputs.add(bindings)
            mapping = load_bindings(bindings)
            if "model" in mapping:
                inputs.add((bindings.parent / mapping["model"]).resolve())
        if draft is not None:
            mapping = draft
        identity = [str(project_path), channel, str(new)]
        stamp = _fingerprint(inputs, doc, draft, identity)
        encoding = bus.get("encoding", "auto")
        previous = read_dbc(old, encoding)
        incoming = previous if old == new else read_dbc(new, encoding)
        options = bus.get("messages", {})
        changes = _changes(_facts(previous, bus["node"], options),
                           _facts(incoming, bus["node"], options), _affected(mapping, channel))
        result["changes"] = changes
        result["requiresMappingReview"] = any(c["category"] == "contract" and c["affected"]
                                               for c in changes)
        candidate = deepcopy(doc)
        candidate["buses"][index]["dbc"] = str(new)
        project = plan(candidate, base)
        if draft is not None:
            project.app_bindings = deepcopy(draft)
        render(project)
        if stamp != _fingerprint(inputs, doc, draft, identity):
            raise ValueError("比较期间输入文件发生变化，请重新预览。")
        if old != new:
            result["token"], result["candidateSha256"] = stamp
        else:
            result["notice"] = "同一路径仅校验当前文件；没有独立的旧版文件，不能判断历史语义是否变化。"
    except Exception as exc:  # cantools also raises parser-specific exception types
        result["errors"].append(str(exc))
    return result
