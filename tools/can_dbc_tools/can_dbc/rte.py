"""Compile independent application definitions and check transport compatibility."""
import math
import re


def tx_member_checks(item):
    """Compile checks for unscaled integer/enum fields; reject unsupported conversions."""
    row = item["desc"]
    field = "value->" + item["name"]
    if (row["length"] > 32 or row["scale"] != "1.0" or row["offset"] != "0.0"
            or item["kind"] not in ("int", "enum") or row["is_float"]):
        raise ValueError(f"{item['name']}: TX groups require unscaled integer/enum fields up to 32 bits")
    bits = row["length"] - int(row["signed"])
    lo, hi = (-(1 << bits) if row["signed"] else 0), (1 << bits) - 1
    if row["minimum"] is not None:
        lo = max(lo, math.ceil(row["minimum"]))
    if row["maximum"] is not None:
        hi = min(hi, math.floor(row["maximum"]))
    if lo > hi:
        raise ValueError(f"{item['name']}: empty representable TX range")
    if item["kind"] == "enum":
        if not all(lo <= code <= hi for code in item["encode"]):
            raise ValueError(f"{item['name']}: TX choice outside DBC bounds")
        return [f"(unsigned){field} > {item['limit']}u"]
    bits = int(re.search(r"\d+", item["type"]).group()) - int(row["signed"])
    type_min = -(1 << bits) if row["signed"] else 0
    suffix = "" if row["signed"] else "u"
    checks = []
    if lo > type_min:
        checks.append(f"{field} < {lo}{suffix}")
    if hi < (1 << bits) - 1:
        checks.append(f"{field} > {hi}{suffix}")
    return checks


def build_groups(groups, signals, rows, raw_fields):
    """Resolve groups after binding, so channel and message are both known."""
    if not isinstance(groups, dict):
        raise ValueError("groups must be an object")
    index = {s["name"]: s for s in signals}
    reserved = set("auto break case char const continue default do double else enum extern float for "
                   "goto if inline int long register restrict return short signed sizeof static struct "
                   "switch typedef union unsigned void volatile while bool true false NULL".split())
    result = {"in": [], "out": [], "events": []}
    if not isinstance(raw_fields, dict):
        raise ValueError("tx_group_raw must be an object")
    used_raw = set()
    for name, spec in groups.items():
        if (not re.fullmatch("[a-z][a-z0-9_]*", name) or name in index
                or name in ("count", "signal_status", "signal_id")):
            raise ValueError(f"{name}: invalid or conflicting group name")
        direction = spec.get("direction") if isinstance(spec, dict) else None
        if direction == "out":
            if (set(spec) != {"direction", "members", "producer", "on_reject"}
                    or not isinstance(spec["producer"], str)
                    or not re.fullmatch("[a-z][a-z0-9_]*", spec["producer"])
                    or spec["on_reject"] not in ("keep_last", "drop")):
                raise ValueError(f"{name}: TX group needs a producer and keep_last or drop policy")
        elif direction != "in" or set(spec) != {"direction", "members"}:
            raise ValueError(f"{name}: invalid RX group")
        names = spec["members"]
        if (not isinstance(names, list) or not names or not all(isinstance(n, str) for n in names)
                or len(set(names)) != len(names)):
            raise ValueError(f"{name}: expected distinct group members")
        members = []
        for field in names:
            item = index.get(field)
            if field in reserved or item is None or item["direction"] != direction:
                raise ValueError(f"{name}: invalid {direction} member {field}")
            if members and item["desc"]["symbol"] != members[0]["desc"]["symbol"]:
                raise ValueError(f"{name}: {field} is in a different frame")
            members.append(item)
        entry = dict(name=name, members=members, status_member=members[0]["status_member"])
        if direction == "out":
            symbol = members[0]["desc"]["symbol"]
            event = members[0]["desc"]["period"] == 0
            if event != (spec["on_reject"] == "drop"):
                raise ValueError(f"{name}: events require drop, periodic groups require keep_last")
            mapped = {s["name"] for s in signals if s.get("desc", {}).get("symbol") == symbol}
            if set(names) != mapped:
                raise ValueError(f"{name}: group must own every mapped field in its frame")
            raw = raw_fields.get(name, [])
            wire = {r["signal"] for r in rows if r["symbol"] == symbol}
            unbound = wire - {s["desc"]["signal"] for s in members}
            if (not isinstance(raw, list) or not all(isinstance(f, str) for f in raw)
                    or len(raw) != len(unbound) or set(raw) != unbound):
                raise ValueError(f"{name}: declare the unbound wire fields in tx_group_raw")
            if event and (unbound or name in raw_fields):
                raise ValueError(f"{name}: an event requires every wire field, no raw fallback")
            checks = []
            for item in members:
                if item.get("tx_group"):
                    raise ValueError(f"{item['name']}: overlapping TX groups")
                item["tx_group"] = name
                checks.extend(tx_member_checks(item))
                if event:
                    if "INVALID" in item.get("enum_values", []):
                        checks.append(f"value->{item['name']} == APP_{item['upper']}_INVALID")
            entry.update(producer=spec["producer"], checks=checks, symbol=symbol)
            if event:
                result["events"].append(entry)
                continue
            used_raw.add(name)
        result[direction].append(entry)
    if raw_fields.keys() - used_raw:
        raise ValueError("tx_group_raw references an unknown TX group")
    return result


def build_model(bindings, entries, rows):
    mapped = {s["name"]: s for s in entries}
    rules = {s["name"]: s for s in bindings["signals"]}
    signals, enums, aliases = [], [], []
    groups = {}
    for name, spec in bindings["_model"].items():
        if not re.fullmatch("[a-z][a-z0-9_]*", name) or name == "count" or not isinstance(spec, dict):
            raise ValueError(f"Invalid application signal {name}")
        ctype = spec.get("type")
        initial = spec.get("default", 0)
        item = mapped.pop(name, {"name": name, "upper": name.upper(), "direction": "local"})
        group = spec.get("enum_group")
        # 设备已经给出线编码时，按原始整数发送，避免无效码经过浮点换算。
        if name in rules and "raw" in rules[name]:
            desc = item["desc"]
            if rules[name]["raw"] is not True or item["direction"] != "out":
                raise ValueError(f"{name}: raw requires a TX signal and raw=true")
            if desc["is_float"] or item["kind"] == "enum" or ctype != desc["ctype"]:
                raise ValueError(f"{name}: raw needs the matching integer storage type")
            item.update(kind="int", type=ctype)
        if "enum_group" in spec and (ctype != "enum" or not isinstance(group, str) or
                                     not re.fullmatch("[a-z][a-z0-9_]*", group)):
            raise ValueError(f"{name}: invalid enum_group")
        if ctype == "enum":
            values = spec.get("values")
            if (not isinstance(values, list) or not values or
                    not all(isinstance(v, str) and re.fullmatch("[A-Z0-9_]+", v) for v in values)
                    or len(set(values)) != len(values)):
                raise ValueError(f"{name}: invalid enum")
            ctype = f"app_{name}_t"
            prefix = f"APP_{name.upper()}"
            if group:
                shared_type = f"rte_{group}_t"
                shared_prefix = f"RTE_{group.upper()}"
                constants = [{"name": f"{shared_prefix}_{v}", "value": i} for i, v in enumerate(values)]
                if group not in groups:
                    groups[group] = values
                    enums.append(dict(name=shared_type, constants=constants))
                elif groups[group] != values:
                    raise ValueError(f"{name}: enum_group {group} must use the same ordered values")
                aliases.append(dict(name=ctype, shared_type=shared_type, constants=[
                    dict(name=f"{prefix}_{v}", target=c["name"]) for v, c in zip(values, constants)
                ]))
            else:
                constants = [{"name": f"{prefix}_{v}", "value": i} for i, v in enumerate(values)]
                enums.append(dict(name=ctype, constants=constants))
            item["enum_values"] = values
            low, high = 0, len(values)-1
            if name in rules:
                labels = [c["name"][len(name)+5:] for c in item.get("enum_constants", [])]
                # Each element names the application value for this raw code.
                codes = rules[name].get("raw_values", labels)
                if (not labels or not isinstance(codes, list) or len(codes) != len(labels)
                        or not all(v in values for v in codes)
                        or (item["direction"] == "out" and sorted(codes) != sorted(values))):
                    raise ValueError(f"{name}: incompatible raw_values")
                if item["direction"] == "in":
                    item["decode"] = [constants[values.index(v)]["name"] for v in codes]
                else:
                    item["encode"] = [codes.index(v) for v in values]
        elif ctype in ("bool", "float"):
            low, high = (0, 1) if ctype == "bool" else (-3.4e38, 3.4e38)
        elif isinstance(ctype, str) and re.fullmatch("u?int(8|16|32|64)_t", ctype):
            bits = int(re.search(r"\d+", ctype).group())
            low = 0 if ctype.startswith("u") else -(1 << (bits-1))
            high = low + (1 << bits) - 1
        else:
            raise ValueError(f"{name}: unsupported type {ctype}")
        if item.get("type", ctype) != ctype:
            raise ValueError(f"{name}: incompatible application and transport types")
        if type(initial) is not int or not low <= initial <= high:
            raise ValueError(f"{name}: invalid integer default")
        item.update(type=ctype, initial=initial, limit=high if spec["type"] == "enum" else None)
        mode = spec.get("status", "full")
        if mode not in ("full", "valid") or (mode == "valid" and item["direction"] == "in"):
            raise ValueError(f"{name}: status must be full for RX; local/TX allow full or valid")
        item["status_full"] = mode == "full"
        item["status_member"] = ("rx_" + item["desc"]["symbol"]
                                 if item["direction"] == "in" else "status_" + name)
        item["guard"] = None
        if item["direction"] == "out":
            width = item["desc"]["length"]
            if item["kind"] == "int" and width != int(re.search(r"\d+", ctype).group()):
                if item["desc"]["signed"]:
                    bound = 1 << (width - 1)
                    item["guard"] = f"value < -{bound}LL || value >= {bound}LL"
                else:
                    item["guard"] = f"value >= {1 << width}ULL"
        signals.append(item)
    if mapped or not signals:
        raise ValueError(f"Missing application definitions: {list(mapped)}")
    frame_groups = build_groups(bindings.get("_groups", {}), signals, rows,
                                bindings.get("tx_group_raw", {}))
    return dict(signals=signals, enums=enums, aliases=aliases,
                rx_groups=frame_groups["in"], tx_groups=frame_groups["out"],
                event_groups=frame_groups["events"])
