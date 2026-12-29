"""pywebview desktop front end.

The HTML/CSS/JS lives in ``webui/``.  All project rules stay in
``project.py`` / ``generator.py``; the editable state is in ``session.py``.
This module only connects native dialogs and the webview to that session.
"""
from pathlib import Path
import threading

from .session import Session

WEB_DIR = Path(__file__).with_name("webui")
JSON_TYPES = ("JSON 工程 (*.json)", "所有文件 (*.*)")
DBC_TYPES = ("CAN 数据库 (*.dbc)", "所有文件 (*.*)")


def _first_path(result):
    if not result:
        return None
    if isinstance(result, (str, Path)):
        return Path(result)
    return Path(result[0]) if len(result) else None


class WebApi:
    """Methods reachable as ``window.pywebview.api.<name>(...)`` from the page."""

    def __init__(self, session, window=None):
        self._session = session
        self._window = window
        self._lock = threading.RLock()
        session.confirm = self._confirm
        if window is not None:
            self._attach(window)

    def _attach(self, window):
        self._window = window
        window.events.closing += self._closing

    # ---- native dialogs -------------------------------------------------
    def _confirm(self, text):
        if self._window is None:
            return True
        return bool(self._window.create_confirmation_dialog("未保存", text))

    def _closing(self):
        return True if not self._session.dirty else self._confirm("放弃未保存的修改？")

    def _pick_file(self, file_types):
        if self._window is None:
            return None
        import webview
        result = self._window.create_file_dialog(
            webview.FileDialog.OPEN, directory=str(self._session.path.parent), file_types=file_types)
        return _first_path(result)

    def _pick_save_path(self):
        if self._window is None:
            return None
        import webview
        result = self._window.create_file_dialog(
            webview.FileDialog.SAVE, directory=str(self._session.path.parent),
            save_filename=self._session.path.name, file_types=JSON_TYPES)
        return _first_path(result)

    def _pick_folder(self):
        if self._window is None:
            return None
        import webview
        result = self._window.create_file_dialog(
            webview.FileDialog.FOLDER, directory=str(self._session.path.parent))
        return _first_path(result)

    # ---- replies ---------------------------------------------------------
    def _reply(self, **extra):
        state = self._session.snapshot()
        if self._window is not None:
            try:
                suffix = " *" if state["dirty"] else ""
                self._window.set_title(f"{state['name']}{suffix} — CAN DBC Tools")
            except Exception:
                pass
        return {"state": state, **extra}

    # ---- commands used by the page --------------------------------------
    def state(self):
        with self._lock:
            return self._reply()

    def new_project(self):
        with self._lock:
            self._session.new_project()
            return self._reply()

    def open_project(self):
        with self._lock:
            path = self._pick_file(JSON_TYPES)
            if path is not None:
                self._session.open_path(path)
            return self._reply()

    def save(self):
        with self._lock:
            if self._session.fresh:
                return self.save_as()
            self._session.save_current()
            return self._reply()

    def save_as(self):
        with self._lock:
            path = self._pick_save_path()
            if path is not None:
                self._session.save_as_path(path)
            return self._reply()

    def rte_data(self):
        with self._lock:
            try:
                return self._session.rte_data()
            except Exception as exc:
                return {"error": str(exc)}

    def apply_rte(self, model, bindings):
        with self._lock:
            try:
                self._session.apply_rte(model, bindings)
            except Exception as exc:
                return {"error": str(exc)}
            return self._reply()

    def group_data(self):
        with self._lock:
            try:
                return self._session.group_data()
            except Exception as exc:
                return {"error": str(exc)}

    def edit_group(self, original, name, spec, raw, preview):
        with self._lock:
            try:
                files = self._session.edit_group(original, name, spec, raw, preview)
            except Exception as exc:
                return {"error": str(exc)}
            if preview:
                return {"files": files}
            return self._reply()

    def validate(self):
        with self._lock:
            self._session.validate()
            return self._reply()

    def preview(self):
        with self._lock:
            return self._reply(files=self._session.preview())

    def set_controller(self, index, key, value):
        with self._lock:
            self._session.set_controller(index, key, value)
            return self._reply()

    def set_stack(self, index, values):
        with self._lock:
            self._session.set_stack(index, values)
            return self._reply()

    def apply_rx_budget(self, budget):
        with self._lock:
            self._session.apply_rx_budget(budget)
            return self._reply()

    def hardware(self, budget, uds):
        with self._lock:
            try:
                return self._session.hardware(budget, uds)
            except Exception as exc:
                return {"error": str(exc)}

    def export_hardware(self, budget, uds):
        from .hardware_export import export_hardware
        with self._lock:
            try:
                if self._session.dirty or self._session.fresh:
                    raise ValueError("请先保存工程，再导出硬件候选文件")
                folder = self._pick_folder()
                if not folder:
                    return {}
                dest = export_hardware(self._session.doc, self._session.path, folder, budget, uds)
                return {"folder": str(dest)}
            except Exception as exc:
                return {"error": str(exc)}

    def build(self):
        with self._lock:
            if not self._session.build(self._pick_save_path):
                return self._reply()
            return self._reply(files=self._session.preview(), showPreview=True)

    def select_bus(self, index):
        with self._lock:
            self._session.select_bus(index)
            return self._reply()

    def set_bus_field(self, index, key, value):
        with self._lock:
            self._session.set_bus_field(index, key, value)
            return self._reply()

    def set_reserved(self, index, text):
        with self._lock:
            self._session.set_reserved(index, text)
            return self._reply()

    def reset_messages(self, index):
        with self._lock:
            self._session.reset_messages(index)
            return self._reply()

    def set_message(self, index, name, key, value):
        with self._lock:
            self._session.set_message(index, name, key, value)
            return self._reply()

    def set_output(self, text):
        with self._lock:
            self._session.set_output(text)
            return self._reply()

    def choose_output(self):
        with self._lock:
            folder = self._pick_folder()
            if folder is not None:
                self._session.set_output_folder(folder)
            return self._reply()

    def add_dbc(self):
        with self._lock:
            path = self._pick_file(DBC_TYPES)
            if path is not None:
                self._session.add_dbc(path)
            return self._reply()

    def replace_dbc(self, index):
        with self._lock:
            path = self._pick_file(DBC_TYPES)
            if path is None:
                return {}
            try:
                return {"audit": self._session.preview_dbc(index, path)}
            except Exception as exc:
                self._session.status(exc, True)
                return self._reply()

    def accept_dbc(self, index, path, token, mapping_reviewed=False):
        with self._lock:
            accepted = self._session.accept_dbc(index, path, token, mapping_reviewed)
            return self._reply(accepted=accepted)

    def remove_bus(self, index):
        with self._lock:
            self._session.remove_bus(index)
            return self._reply()


def run(path):
    import webview
    session = Session(path)
    api = WebApi(session)
    window = webview.create_window(
        "CAN DBC Tools", str(WEB_DIR / "index.html"),
        js_api=api, width=1220, height=800, min_size=(960, 600),
        background_color="#eef1f5", text_select=True,
    )
    api._attach(window)
    webview.start(debug=False)
    return 0
