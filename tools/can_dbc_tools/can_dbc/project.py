"""Project persistence and DBC planning. Paths are relative to the project file."""
from dataclasses import dataclass
import hashlib
from pathlib import Path
import json
import os
import tempfile

import cantools
from cantools.database.can import c_source

from .batch import output_path


def write_text(path, text):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n",
                                     dir=path.parent, delete=False) as tmp:
        tmp.write(text)
    try:
        os.replace(tmp.name, path)
    finally:
        Path(tmp.name).unlink(missing_ok=True)


def load(path):
    doc = json.loads(Path(path).read_text(encoding="utf-8-sig"))
    if not isinstance(doc, dict) or doc.get("version") != 1 or not isinstance(doc.get("buses"), list):
        raise ValueError("需要 version=1 和 buses 数组")
    if not isinstance(doc.get("output"), str):
        raise ValueError("output 应为目录路径")
    if "app_bindings" in doc and not isinstance(doc["app_bindings"], str):
        raise ValueError("app_bindings 应为应用绑定 JSON 文件路径")
    for bus in doc["buses"]:
        if not isinstance(bus, dict) or not isinstance(bus.get("dbc"), str) or not isinstance(bus.get("node"), str):
            raise ValueError("通道须包含 dbc 路径和 node 节点名")
        number(bus.get("channel"), "CAN", 3)
        number(bus.get("timeout_ms", 1000), "timeout_ms")
        if not isinstance(bus.get("messages", {}), dict):
            raise ValueError("messages 应为对象")
        if bus.get("encoding", "auto") not in ("auto", "utf-8-sig", "gb18030", "cp1252"):
            raise ValueError("不支持的 DBC 编码")
        for value in bus.get("reserved_ids", []):
            number(value, "reserved_ids", 2047)
    return doc


def save(path, doc):
    write_text(path, json.dumps(doc, ensure_ascii=False, indent=2) + "\n")


def read_dbc(path, encoding="auto"):
    if encoding == "auto":
        try:
            path.read_text(encoding="utf-8-sig")
            encoding = "utf-8-sig"
        except UnicodeDecodeError:
            encoding = "cp1252"
    return cantools.database.load_file(path, database_format="dbc", encoding=encoding, strict=True)


@dataclass
class Frame:
    channel: int
    codec_prefix: str
    msg: object
    direction: str
    period: int
    timeout: int
    request_latest: bool = False
    alternate_period: int = 0

    @property
    def symbol(self):
        return f"can{self.channel}_" + c_source.camel_to_snake_case(self.msg.name)

    @property
    def codec(self):
        return self.codec_prefix + "_" + c_source.camel_to_snake_case(self.msg.name)


@dataclass
class Plan:
    output: Path
    databases: dict
    frames: list
    channels: list
    sources: dict
    app_bindings: object = None
    hardware_profile: str = ""
    rx_budget: int = 16
    input_digest: str = ""

    def rows(self):
        return [dict(bus=f"CAN{f.channel}", name=f.msg.name, id=hex(f.msg.frame_id),
                     extended=f.msg.is_extended_frame, dlc=f.msg.length, direction=f.direction,
                     period_ms=f.period, timeout_ms=f.timeout, signals=len(f.msg.signals),
                     **({"request_latest": True} if f.request_latest else {}),
                     **({"alternate_period_ms": f.alternate_period} if f.alternate_period else {}))
                for f in self.frames]


def number(value, label, limit=65535):
    if type(value) is not int or not 0 <= value <= limit:
        raise ValueError(f"{label} 应为 0..{limit} 整数")
    return value


CONTROLLER_OPTIONS = {
    "baud": (500000, 125000, 250000, 1000000),
    "sample_point": (7500, 8000, 8750),
    "tx_mailboxes": (16, 8, 4),
    "irq_priority": (2, 3),
}


def controller_config(bus):
    """CVM0146 classic CAN settings. Board wiring follows the physical channel."""
    options = bus.get("controller", {})
    if not isinstance(options, dict) or set(options) - CONTROLLER_OPTIONS.keys():
        raise ValueError("控制器配置包含未知参数")
    values = {}
    for key, choices in CONTROLLER_OPTIONS.items():
        value = options.get(key, choices[0])
        if type(value) is not int or value not in choices:
            raise ValueError(f"CAN{bus['channel']} {key} 应为 {choices}")
        values[key] = value
    return values


def plan(doc, base, editing=False, product_root=None):
    if not doc.get("output", "").strip() or not doc.get("buses"):
        raise ValueError("需要输出目录和至少一个 CAN 通道")
    result = Plan(output_path(base / doc["output"]), {}, [], [], {})
    result.hardware_profile = doc.get("hardware_profile", "")
    if result.hardware_profile not in ("", "standard", "evb_body_demo", "turn_lamp", "cvm0146_evb"):
        raise ValueError("不支持的 CAN 硬件产品配置")
    if "rx_budget" in doc:
        if result.hardware_profile not in ("standard", "cvm0146_evb", "evb_body_demo"):
            raise ValueError("本工程不支持正式 RX 邮箱预算")
        budget = doc["rx_budget"]
        if type(budget) is not int or not 1 <= budget <= 16:
            raise ValueError("每路 RX 邮箱预算应为 1～16")
        result.rx_budget = budget
    standard = result.hardware_profile == "standard"
    if product_root is not None and result.output != output_path(product_root / "generated/can"):
        raise ValueError("standard product output must be generated/can")
    inputs = []

    def capture(path):
        """Read once; hash the exact bytes used by the standard plan."""
        path = output_path(path)
        if product_root is not None and not path.is_relative_to(product_root):
            raise ValueError("standard CAN inputs must remain in the product directory")
        data = path.read_bytes()
        inputs.append(hashlib.sha256(data).hexdigest())
        return data

    loaded, channels = {}, set()
    for bus in sorted(doc["buses"], key=lambda b: b["channel"]):
        ch = number(bus["channel"], "CAN", 3)
        if ch in channels:
            raise ValueError(f"CAN{ch} 重复配置")
        channels.add(ch)
        path = base / bus["dbc"] if standard else (base / bus["dbc"]).resolve()
        encoding = bus.get("encoding", "auto")
        key = (path, encoding)
        if key not in loaded:
            if standard:
                raw = capture(path)
                if encoding == "auto":
                    try:
                        text = raw.decode("utf-8-sig")
                    except UnicodeDecodeError:
                        text = raw.decode("cp1252")
                else:
                    text = raw.decode(encoding)
                loaded[key] = cantools.database.load_string(text, database_format="dbc", strict=True)
            else:
                loaded[key] = read_dbc(path, encoding)
        db = loaded[key]
        # Every channel owns its codec, even when two channels share a DBC file.
        # Channel-suffixed prefixes keep type and function names unambiguous.
        prefix = f"dbc_generated_can{ch}"
        result.databases[prefix] = db
        result.channels.append(ch)
        node = bus["node"]
        if node not in {n.name for n in db.nodes}:
            raise ValueError(f"CAN{ch} 未找到节点 {node}，可选节点: {[n.name for n in db.nodes]}")
        if "controller" in bus and not result.hardware_profile:
            raise ValueError("控制器参数需要正式硬件产品配置")
        result.sources[ch] = {"dbc": bus["dbc"], "node": node, "controller": controller_config(bus)}
        if result.hardware_profile == "evb_body_demo":
            from .stack import stack_config
            result.sources[ch]["stack"] = stack_config(bus)
        elif "stack" in bus:
            raise ValueError("当前只有 Body Demo 支持受管通信栈")
        overrides = bus.get("messages", {})
        unknown = set(overrides) - {m.name for m in db.messages}
        if unknown and not editing:
            raise ValueError(f"CAN{ch} 配置引用了不存在的报文 {sorted(unknown)}")
        ids, names = set(), set()
        default = number(bus.get("timeout_ms", 1000), "timeout_ms")
        if len(db.messages) > 65535:
            raise ValueError("DbcComm 的报文数量超过 uint16_t 范围")
        for m in db.messages:
            label = f"CAN{ch} {m.name}"
            if m.is_fd or not 1 <= m.length <= 8:
                raise ValueError(f"{label} 仅支持经典 CAN，DLC 1..8")
            if m.is_multiplexed():
                raise ValueError(f"{label} 暂不支持复用信号")
            if not m.signals or any(s.length > 64 or not s.scale for s in m.signals):
                raise ValueError(f"{label} 信号为空、位宽超限或比例为零")
            fields = [c_source.camel_to_snake_case(s.name) for s in m.signals]
            name = c_source.camel_to_snake_case(m.name)
            if name in names or len(set(fields)) != len(fields):
                raise ValueError(f"{label} C 标识符冲突")
            names.add(name)
            opt = overrides.get(m.name, {})
            extra = set(opt) - {"direction", "period_ms", "timeout_ms", "request_latest", "alternate_period_ms"}
            if extra:
                raise ValueError(f"{label} 未知参数 {extra}")
            auto = "tx" if node in m.senders else ("rx" if node in m.receivers else "off")
            direction = opt.get("direction", auto)
            if direction not in ("rx", "tx", "off"):
                raise ValueError(f"{label} 方向需为 rx/tx/off")
            if not editing and direction != "off":
                if m.frame_id in ids:
                    raise ValueError(f"{label} DbcComm 同一通道 ID 重复")
                if not m.is_extended_frame and m.frame_id in bus.get("reserved_ids", []):
                    raise ValueError(f"{label} 占用保留 ID {m.frame_id:#x}")
                ids.add(m.frame_id)
            period = number(opt.get("period_ms", m.cycle_time or 0), label + " period_ms")
            timeout = number(opt.get("timeout_ms", default), label + " timeout_ms")
            latest = opt.get("request_latest", False)
            if type(latest) is not bool:
                raise ValueError(f"{label}: request_latest must be boolean")
            alternate = number(opt.get("alternate_period_ms", 0), label + " alternate_period_ms")
            if not editing and "alternate_period_ms" in opt and alternate in (0, period):
                raise ValueError(f"{label}: alternate period must be nonzero and differ from base")
            if not editing and (latest or alternate) and (direction != "tx" or not period):
                raise ValueError(f"{label}: scheduling options need a periodic TX frame")
            if not editing and (latest or alternate) and not doc.get("app_bindings"):
                raise ValueError(f"{label}: scheduled transmission requires a periodic RTE group")
            result.frames.append(Frame(ch, prefix, m, direction, period, timeout, latest, alternate))
    for direction in ("rx", "tx"):
        if sum(f.direction == direction for f in result.frames) > 65535:
            raise ValueError(f"DbcComm {direction} 表超过 uint16_t 范围")
    if not editing and not any(f.direction != "off" for f in result.frames):
        raise ValueError("没有启用的收发报文，请检查节点和方向")
    if doc.get("app_bindings"):
        from .mapping import load_bindings
        path = base / doc["app_bindings"]
        if standard:
            result.app_bindings = load_bindings(path, read_json=lambda path: json.loads(capture(path).decode("utf-8-sig")))
            if "_model" not in result.app_bindings:
                raise ValueError("standard profile requires a named application signal model")
        else:
            result.app_bindings = load_bindings(path.resolve())
        result.app_bindings["_file"] = doc["app_bindings"]
    if standard:
        snapshot = json.dumps({"project": doc, "inputs": inputs}, sort_keys=True,
                              ensure_ascii=False, separators=(",", ":"))
        result.input_digest = hashlib.sha256(snapshot.encode("utf-8")).hexdigest()
    return result
