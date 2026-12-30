"""Editing state and commands for the desktop UI, independent of any toolkit."""
import copy
from hashlib import sha256
import os
from pathlib import Path

from . import editor
from .batch import require_idle
from .generator import generate, render
from .project import CONTROLLER_OPTIONS, controller_config, load, number, plan, read_dbc


ENCODINGS = ("auto", "utf-8-sig", "gb18030", "cp1252")


def relative(path, base):
    try:
        return Path(os.path.relpath(path, base)).as_posix()
    except ValueError:  # different Windows drives
        return str(path)


class Session:
    """A project file plus the transient UI state (selected bus, status text)."""

    def __init__(self, path):
        self.path = Path(path).resolve()
        self.doc = load(self.path)
        self.rte_draft = None
        self.fresh = False
        self.dirty = False
        self.bus_index = 0 if self.doc["buses"] else -1
        self._reviewed_dbc = {}
        self.confirm = lambda text: True
        self.status_text = "就绪"
        self.status_error = False

    # ---- state ---------------------------------------------------------
    def status(self, text, error=False):
        self.status_text = str(text)
        self.status_error = bool(error)

    def changed(self):
        self.dirty = True
        self.status("配置已更改，生成前请校验工程")

    def discard(self):
        return not self.dirty or bool(self.confirm("放弃未保存的修改？"))

    def _resolve(self, index):
        index = int(index)
        if not 0 <= index < len(self.doc["buses"]):
            raise IndexError("通道不存在")
        return index, self.doc["buses"][index]

    def detail(self):
        """Nodes and editable frames for the selected bus."""
        bus = self.doc["buses"][self.bus_index] if 0 <= self.bus_index < len(self.doc["buses"]) else None
        if bus is None:
            return None
        try:
            db = read_dbc(self.path.parent / bus["dbc"], bus.get("encoding", "auto"))
            nodes = [n.name for n in db.nodes]
            single = dict(self.doc, buses=[bus], output=".")
            frames = plan(single, self.path.parent, editing=True).frames
        except Exception as exc:
            return {"nodes": [], "frames": [], "counts": {"rx": 0, "tx": 0, "off": 0}, "error": str(exc)}
        rows = []
        for f in frames:
            m = f.msg
            rows.append({
                "name": m.name,
                "id": f"0x{m.frame_id:X}",
                "extended": bool(m.is_extended_frame),
                "dlc": m.length,
                "direction": f.direction,
                "period": f.period,
                "timeout": f.timeout,
                "requestLatest": f.request_latest,
                "alternatePeriod": f.alternate_period,
                "signalCount": len(m.signals),
                "signals": [{
                    "name": s.name, "start": s.start, "length": s.length,
                    "byteOrder": "Intel" if s.byte_order == "little_endian" else "Motorola",
                    "type": "浮点" if s.is_float else ("有符号" if s.is_signed else "无符号"),
                    "scale": s.scale, "offset": s.offset, "unit": s.unit or "",
                } for s in m.signals],
            })
        counts = {d: sum(f.direction == d for f in frames) for d in ("rx", "tx", "off")}
        return {"nodes": nodes, "frames": rows, "counts": counts, "error": ""}

    def snapshot(self):
        buses = []
        for b in self.doc["buses"]:
            reserved = b.get("reserved_ids", [])
            buses.append({
                "channel": b["channel"], "node": b["node"], "encoding": b.get("encoding", "auto"),
                "timeout_ms": b.get("timeout_ms", 1000), "dbc": b["dbc"], "dbcName": Path(b["dbc"]).name,
                "reserved": list(reserved), "reservedText": ", ".join(hex(n) for n in reserved),
            })
        return {
            "path": str(self.path), "name": self.path.name,
            "dirty": self.dirty, "fresh": self.fresh,
            "output": self.doc.get("output", ""),
            "selectedBus": self.bus_index,
            "controllerOptions": CONTROLLER_OPTIONS,
            "hardwareProfile": self.doc.get("hardware_profile", ""),
            "rxBudget": self.doc.get("rx_budget", 16),
            "buses": buses,
            "current": self.detail(),
            "status": {"text": self.status_text, "error": self.status_error},
        }

    def _check_current(self):
        detail = self.detail()
        if detail and detail["error"]:
            self.status(detail["error"], True)
        return detail

    # ---- editing -------------------------------------------------------
    def select_bus(self, index):
        try:
            index = int(index)
        except (TypeError, ValueError):
            index = -1
        self.bus_index = index if 0 <= index < len(self.doc["buses"]) else -1
        self._check_current()
        return self.snapshot()

    def set_bus_field(self, index, key, value):
        try:
            index, bus = self._resolve(index)
            if key == "channel":
                value = number(value, "CAN", 3)
            elif key == "timeout_ms":
                value = number(value, "timeout_ms")
            elif key == "encoding":
                if value not in ENCODINGS:
                    raise ValueError("不支持的 DBC 编码")
            elif key == "node":
                if not isinstance(value, str) or not value:
                    raise ValueError("节点名不能为空")
            else:
                raise ValueError(f"未知通道参数 {key}")
        except (IndexError, TypeError, ValueError) as exc:
            self.status(exc, True)
            return self.snapshot()
        defaults = {"encoding": "auto", "timeout_ms": 1000}
        if bus.get(key, defaults.get(key)) != value:
            bus[key] = value
            self.bus_index = index
            self.changed()
            self._check_current()
        return self.snapshot()

    def set_reserved(self, index, text):
        try:
            values = [int(x.strip(), 0) for x in str(text).split(",") if x.strip()]
            if any(not 0 <= v <= 2047 for v in values):
                raise ValueError
        except ValueError:
            self.status("保留 ID 需要逗号分隔的标准帧 ID，已恢复原值", True)
            return self.snapshot()
        try:
            index, bus = self._resolve(index)
        except (IndexError, TypeError, ValueError) as exc:
            self.status(exc, True)
            return self.snapshot()
        if bus.get("reserved_ids", []) != values:
            bus["reserved_ids"] = values
            self.bus_index = index
            self.changed()
            self._check_current()
        return self.snapshot()

    def reset_messages(self, index):
        try:
            index, bus = self._resolve(index)
        except (IndexError, TypeError, ValueError) as exc:
            self.status(exc, True)
            return self.snapshot()
        if bus.get("messages"):
            bus["messages"] = {}
            self.bus_index = index
            self.changed()
            self._check_current()
        return self.snapshot()

    def set_message(self, index, name, key, value):
        try:
            index, bus = self._resolve(index)
            self.bus_index = index
            detail = self.detail()
            if detail is None or detail["error"]:
                raise ValueError(detail["error"] if detail else "未选择通道")
            if not any(f["name"] == name for f in detail["frames"]):
                raise ValueError(f"未知报文 {name}")
            if key == "direction":
                if value not in ("rx", "tx", "off"):
                    raise ValueError("方向需为 rx/tx/off")
            elif key in ("period_ms", "timeout_ms"):
                value = number(value, f"{name} {key}", 65535)
            else:
                raise ValueError(f"未知报文参数 {key}")
        except (IndexError, TypeError, ValueError) as exc:
            self.status(exc, True)
            return self.snapshot()
        bus.setdefault("messages", {}).setdefault(name, {})[key] = value
        self.changed()
        return self.snapshot()

    def set_controller(self, index, key, value):
        try:
            index, bus = self._resolve(index)
            if not self.doc.get("hardware_profile"):
                raise ValueError("当前工程仅支持候选预览")
            if key not in CONTROLLER_OPTIONS:
                raise ValueError("未知控制器参数")
            old = controller_config(bus)
            updated = dict(old)
            updated[key] = value
            controller_config(dict(bus, controller=updated))
            if updated != old:
                bus["controller"] = updated
                self.changed()
        except (IndexError, TypeError, ValueError) as exc:
            self.status(exc, True)

    def set_stack(self, index, values):
        from .hardware_export import render_product
        try:
            index, bus = self._resolve(index)
            if self.doc.get("hardware_profile") != "evb_body_demo":
                raise ValueError("当前工程未绑定 Body Demo 通信栈")
            candidate = copy.deepcopy(self.doc)
            candidate["buses"][index]["stack"] = copy.deepcopy(values)
            render_product(plan(candidate, self.path.parent))
            if candidate != self.doc:
                self.doc = candidate
                self.changed()
            else:
                self.status("通信栈配置未改变")
        except Exception as exc:
            self.status(exc, True)

    def hardware(self, budget, uds):
        from .hardware import preview_plan
        from .hardware_export import render_product
        project = self._plan()
        result = preview_plan(project, self.path, budget, uds)
        if project.hardware_profile == "evb_body_demo":
            from .stack import probe_matrix
            for port in result["ports"]:
                if port["configured"]:
                    port["stack"] = copy.deepcopy(project.sources[port["channel"]]["stack"])
            try:
                matrix = probe_matrix(project)
                if matrix:
                    result["probe"] = matrix["ports"][0]
            except ValueError as exc:
                result["productError"] = str(exc)
        # 候选允许独立试算。正式产品约束使用工程预算，不能套用试算值。
        if project.hardware_profile and project.hardware_profile != "standard":
            try:
                render_product(project)
            except ValueError as exc:
                result["productError"] = str(exc)
        return result

    def apply_rx_budget(self, budget):
        from .hardware_export import render_product
        try:
            candidate = dict(self.doc, rx_budget=budget)
            # 先生成到内存，EVB 有诊断和无诊断两种编译配置都要能分配。
            render_product(plan(candidate, self.path.parent))
        except Exception as exc:
            self.status(exc, True)
            return
        if self.doc.get("rx_budget", 16) != budget:
            self.doc["rx_budget"] = budget
            self.changed()
        self.status(f"工程 RX 预算为每路 {budget} 个邮箱，保存并生成后生效")

    def set_output(self, text):
        text = str(text)
        if self.doc.get("output", "") != text:
            self.doc["output"] = text
            self.changed()
        return self.snapshot()

    def set_output_folder(self, directory):
        if not directory:
            return False
        self.doc["output"] = relative(Path(directory), self.path.parent)
        self.changed()
        return True

    # ---- project files -------------------------------------------------
    def new_project(self):
        if not self.discard():
            return False
        self.doc = {"version": 1, "output": "generated", "buses": []}
        self.rte_draft = None
        self._reviewed_dbc.clear()
        self.fresh = True
        self.path = self.path.with_name("untitled.json")
        self.bus_index = -1
        self.dirty = True
        self.status("配置已更改，生成前请校验工程")
        return True

    def open_path(self, path):
        path = Path(path).resolve()
        if not self.discard():
            return False
        try:
            doc = load(path)
        except Exception as exc:
            self.status(exc, True)
            return False
        self._reviewed_dbc.clear()
        self.path, self.doc = path, doc
        self.rte_draft = None
        self.fresh = False
        self.dirty = False
        self.bus_index = 0 if doc["buses"] else -1
        self.status("已打开工程")
        return True

    def _check_group_save(self):
        """Timing or signal mappings may have changed since the group was accepted."""
        self._check_reviewed_dbc()
        mapping = self.rte_draft
        if mapping is None and self.doc.get("app_bindings"):
            from .mapping import load_bindings
            mapping = load_bindings(self.path.parent / self.doc["app_bindings"])
        has_policy = any("request_latest" in m or "alternate_period_ms" in m
                         for bus in self.doc["buses"] for m in bus.get("messages", {}).values())
        if has_policy or (mapping and mapping.get("_groups")):
            project = self._plan()
            editor.validate_group_mapping(project)

    def save_current(self):
        if self.fresh:
            return False
        try:
            self._check_group_save()
            editor.persist(self.path, self.doc, self.rte_draft)
            self.rte_draft = None
        except Exception as exc:
            self.status(exc, True)
            return False
        self.dirty = False
        self.status("工程已保存")
        return True

    def save_as_path(self, dest):
        dest = Path(dest)
        doc = copy.deepcopy(self.doc)
        paths = [(doc, "output")] + [(b, "dbc") for b in doc["buses"]]
        if doc.get("app_bindings"):
            paths.append((doc, "app_bindings"))
        for obj, key in paths:
            if self.fresh and key == "output" and obj[key] == "generated":
                continue
            obj[key] = relative(self.path.parent / obj[key], dest.parent)
        try:
            self._check_group_save()
            separate = dest.resolve() != self.path
            draft = self.rte_draft
            if separate and draft is None and self.doc.get("app_bindings"):
                from .mapping import load_bindings
                mapping = load_bindings(self.path.parent / self.doc["app_bindings"])
                if "_model" in mapping:
                    draft = mapping
            editor.persist(dest, doc, draft, separate)
        except Exception as exc:
            self.status(exc, True)
            return False
        self.path, self.doc, self.dirty = dest.resolve(), doc, False
        self.rte_draft = None
        self.fresh = False
        self.status("工程已保存")
        return True

    # ---- validation / generation ---------------------------------------
    def _check_reviewed_dbc(self):
        """A replacement approved in this session cannot change before save/build."""
        for bus in self.doc["buses"]:
            path = (self.path.parent / bus["dbc"]).resolve()
            expected = self._reviewed_dbc.get(path)
            if expected:
                if sha256(path.read_bytes()).hexdigest() != expected:
                    raise ValueError(f"CAN{bus['channel']} 已确认的 DBC 在外部被改写。"
                                     "请恢复已审核文件，再选择独立的新版本比较。")

    def _forget_unused_matrices(self):
        active = {(self.path.parent / bus["dbc"]).resolve() for bus in self.doc["buses"]}
        for path in self._reviewed_dbc.keys() - active:
            del self._reviewed_dbc[path]

    def _plan(self):
        self._check_reviewed_dbc()
        project = plan(self.doc, self.path.parent)
        if self.rte_draft is not None:
            project.app_bindings = self.rte_draft
        return project

    def rte_data(self):
        return editor.editor_data(self._plan())

    def apply_rte(self, model, bindings):
        self.rte_draft = editor.prepare(self._plan(), model, bindings)
        self.changed()

    def group_data(self):
        return editor.group_data(self._plan())

    def edit_group(self, original, name, spec, raw, preview=False):
        candidate = editor.group_change(self._plan(), original, name, spec, raw)
        if preview:
            return {path: text for path, text in render(candidate).items()
                    if (path.startswith("rte/") or path.startswith("rte_comm.")
                            or path.startswith("dbc_binding_can"))
                    and path.endswith((".h", ".c"))}
        self.rte_draft = candidate.app_bindings
        self.changed()

    def validate(self):
        try:
            result = self._plan()
            render(result)
        except Exception as exc:
            self.status(exc, True)
            return None
        self.status(f"校验通过 · {len(result.frames)} 条报文 · {result.output}")
        return result

    def preview(self):
        try:
            return render(self._plan())
        except Exception as exc:
            self.status(exc, True)
            return None

    def build(self, choose_path=None):
        result = self.validate()
        if result is None:
            return False
        # A known unfinished batch must not cause the GUI to save a dirty project.
        if self.dirty and not self.fresh:
            try:
                require_idle(result.output)
            except ValueError as exc:
                self.status(exc, True)
                return False
        if self.dirty:
            if self.fresh:
                dest = choose_path() if choose_path else None
                if not dest or not self.save_as_path(dest):
                    return False
            elif not self.save_current():
                return False
        try:
            result = self._plan()
            changed = generate(result)
        except Exception as exc:
            self.status(exc, True)
            return False
        self.status(f"已更新 {len(changed)} 个文件 · {result.output}")
        return True

    # ---- channels / DBC files ------------------------------------------
    def add_dbc(self, dbc_path):
        used = {b["channel"] for b in self.doc["buses"]}
        free = sorted(set(range(4)) - used)
        if not free:
            self.status("已配置全部四个通道", True)
            return False
        try:
            path = Path(dbc_path)
            db = read_dbc(path)
            if not db.nodes:
                raise ValueError("DBC 未定义节点")
            self.doc["buses"].append({"channel": free[0], "dbc": relative(path, self.path.parent),
                                      "node": db.nodes[0].name, "timeout_ms": 1000, "messages": {}})
            self.bus_index = len(self.doc["buses"]) - 1
            self.changed()
            self._check_current()
            return True
        except Exception as exc:
            self.status(exc, True)
            return False

    def preview_dbc(self, index, path):
        """Dry-run the replacement against the current project, including unsaved RTE edits."""
        from .replacement import audit
        index, _ = self._resolve(index)
        self._check_reviewed_dbc()
        return audit(self.path, self.doc, self.rte_draft, index, path)

    def accept_dbc(self, index, path, token, mapping_reviewed=False):
        """Revalidate the exact reviewed inputs; never discard channel overrides or drafts."""
        try:
            index, bus = self._resolve(index)
            report = self.preview_dbc(index, path)
            if report["errors"]:
                raise ValueError("; ".join(report["errors"]))
            if report["samePath"]:
                raise ValueError("当前路径只有一个版本，无法作为历史差异确认。")
            if not token or token != report["token"]:
                raise ValueError("工程、绑定或 DBC 已改变，请重新预览并确认。")
            if report["requiresMappingReview"] and mapping_reviewed is not True:
                raise ValueError("请逐项复核业务映射和信号组的含义。")
            bus["dbc"] = relative(report["path"], self.path.parent)
            self._reviewed_dbc[Path(report["path"])] = report["candidateSha256"]
            self._forget_unused_matrices()
            self.bus_index = index
            self.changed()
            self.status("已在内存中替换 DBC；工程尚未保存。")
            return True
        except Exception as exc:
            self.status(exc, True)
            return False

    def replace_dbc(self, index, path, confirm=None):
        """Non-GUI convenience entry. Business contract changes require explicit mapped review."""
        try:
            report = self.preview_dbc(index, path)
            if report["errors"]:
                raise ValueError("; ".join(report["errors"]))
            if report["samePath"]:
                self.status("当前文件校验通过；没有旧版可比较。")
                return True
            if report["requiresMappingReview"] or confirm is None or not confirm(report):
                self.status("未确认替换；工程未修改。")
                return False
            return self.accept_dbc(index, path, report["token"])
        except Exception as exc:
            self.status(exc, True)
            return False

    def remove_bus(self, index):
        try:
            index, _ = self._resolve(index)
        except (IndexError, TypeError, ValueError) as exc:
            self.status(exc, True)
            return False
        buses = self.doc["buses"]
        buses.pop(index)
        self._forget_unused_matrices()
        self.bus_index = min(index, len(buses) - 1) if buses else -1
        self.changed()
        self._check_current()
        return True
