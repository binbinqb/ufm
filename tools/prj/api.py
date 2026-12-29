"""界面仅能操作当前仓库的标准工程。"""
from pathlib import Path
import os
import threading
import xml.etree.ElementTree as ET

from project import check_name, generate_project, local_path, make_plan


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

    def preview(self, name, mode):
        with self._lock:
            self._preview = None
            try:
                plan = make_plan(self._root, name, mode)
            except (OSError, ValueError, ET.ParseError) as error:
                return {"error": str(error)}
            self._preview = plan
            return {"path": str(plan["folder"]), "stack": plan["stack"], "heap": plan["heap"],
                    "created": list(plan["seeds"]), "changed": list(plan["changes"]),
                    "managed": list(plan["files"]), "groups": plan["groups"]}

    def generate(self, name, mode):
        with self._lock:
            try:
                plan = make_plan(self._root, name, mode)
                if self._preview != plan:
                    return {"error": "配置或文件已变化，请重新预览"}
                self._preview = None
                generate_project(plan)
                return {"path": str(plan["folder"])}
            except (OSError, ValueError, ET.ParseError) as error:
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
