"""界面仅能操作当前仓库的标准工程。"""
from pathlib import Path
import json
import os
import threading
import xml.etree.ElementTree as ET

from project import BOARD, CONFIG, check_name, encode_json, generate_project, local_path, make_plan, read_json
import board
import modules
import paired


class WebApi:
    def __init__(self, root):
        self._root = Path(root).resolve()
        self._lock = threading.Lock()
        self._preview = None

    def workspace(self):
        names = []
        directory = self._root / "project"
        if directory.is_dir():
            for item in directory.iterdir():
                try:
                    check_name(item.name)
                    marker = local_path(self._root, "project/" + item.name + "/project.json")
                    if marker.is_file():
                        names.append(item.name)
                except ValueError:
                    continue
        return {"path": str(directory), "projects": sorted(names)}

    def catalog(self):
        return {"required": paired.REQUIRED, "modules": [{"key": key, "name": item["name"], "option": item["option"]}
                            for key, item in modules.load_modules().items()]}

    def preview(self, name, mode, role="cvm0146", enable=None):
        with self._lock:
            self._preview = None
            try:
                plan = make_plan(self._root, name, mode, role, enable)
            except (OSError, ValueError, ET.ParseError) as error:
                return {"error": str(error)}
            self._preview = plan
            return {"path": str(plan["folder"]), "stack": plan["stack"], "heap": plan["heap"],
                    "paired": plan["paired"], "role": plan["role"], "version": plan["version"], "flash": f'{plan["size"] // 1024} KiB · {plan["start"]:#010x}',
                    "created": list(plan["seeds"]), "changed": list(plan["changes"]),
                    "managed": list(plan["files"]), "groups": plan["groups"],
                    "modules": list(plan["modules"]), "can_files": list(plan["can_files"])}

    def generate(self, name, mode, role="cvm0146", enable=None):
        with self._lock:
            try:
                plan = make_plan(self._root, name, mode, role, enable)
                if self._preview != plan:
                    return {"error": "配置或文件已变化，请重新预览"}
                self._preview = None
                generate_project(plan)
                return {"path": str(plan["folder"])}
            except (OSError, ValueError, ET.ParseError) as error:
                return {"error": str(error)}

    def set_option(self, name, key, value):
        """已有工程显式保存模块开关到产品配置，随后必须重新预览。"""
        with self._lock:
            try:
                check_name(name)
                if key not in modules.options(modules.load_modules()) or value not in ("y", "n"):
                    raise ValueError("未知模块开关或取值")
                folder = local_path(self._root, "project/" + name)
                if paired.active(read_json(local_path(folder, "project.json").read_bytes())):
                    if key != "CONFIG_DRIVER_CRC":
                        raise ValueError("该模块由配套模板固定")
                path = local_path(folder, CONFIG)
                lines = []
                seen = False
                for line in path.read_text(encoding="utf-8-sig").splitlines():
                    existing, sep, _ = line.partition("=")
                    if sep and existing.strip() == key:
                        lines.append(key + "=" + value)
                        seen = True
                    else:
                        lines.append(line)
                if not seen:
                    lines.append(key + "=" + value)
                path.write_bytes(("\n".join(lines) + "\n").encode())
                self._preview = None
                return {"ok": True}
            except (OSError, ValueError) as error:
                return {"error": str(error)}

    def pins_catalog(self, order="lqfp"):
        try:
            pins = board.sort_pins(board.load_catalog(), order)
            return {"order": order, "pins": [{"lqfp": pin["lqfp"], "pin": pin["pin"],
                                             "pad": pin["pad"], "default": pin["default"],
                                             "functions": board.functions(pin)} for pin in pins]}
        except (OSError, ValueError) as error:
            return {"error": str(error)}

    def get_pins(self, name):
        try:
            check_name(name)
            path = local_path(local_path(self._root, "project/" + name), BOARD)
            return {"pins": read_json(path.read_bytes()).get("pins", [])}
        except (OSError, ValueError) as error:
            return {"error": str(error)}

    def pins_text(self, items=None, mode="define"):
        try:
            catalog = board.load_catalog()
            if items is None:
                return {"error": "请先选择工程"}
            entries, problems = board.check_pins(items, catalog)
            if problems:
                return {"error": "；".join(problems)}
            return {"text": board.render_text(entries, mode)}
        except (OSError, ValueError) as error:
            return {"error": str(error)}

    def set_pins(self, name, items):
        """保存引脚配置到产品 board.json，随后通过预览确认生成差异。"""
        with self._lock:
            try:
                check_name(name)
                entries, problems = board.check_pins(items, board.load_catalog())
                if problems:
                    return {"error": "；".join(problems)}
                folder = local_path(self._root, "project/" + name)
                if paired.active(read_json(local_path(folder, "project.json").read_bytes())):
                    raise ValueError("配套工程固定使用 EVB 引脚")
                path = local_path(folder, BOARD)
                current = json.loads(path.read_text(encoding="utf-8-sig"))
                current["pins"] = entries
                path.write_bytes(encode_json(current))
                self._preview = None
                return {"ok": True, "pins": entries}
            except (OSError, ValueError) as error:
                return {"error": str(error)}

    def open_result(self, name, kind):
        try:
            check_name(name)
            folder = local_path(self._root, "project/" + name)
            if not local_path(folder, "project.json").is_file():
                return {"error": "找不到标准工程清单"}
            path = folder
            if kind == "keil":
                plan = make_plan(self._root, name, "refresh")
                if plan["changes"]:
                    return {"error": "工程有待更新的文件，请先刷新"}
                path = local_path(folder, name + ".uvprojx")
            os.startfile(str(path))
            return {"ok": True}
        except (OSError, ValueError, ET.ParseError) as error:
            return {"error": str(error)}
