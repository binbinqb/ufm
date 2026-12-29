"""RTE editor data contract. Keep transport inference in the C generator."""
from copy import copy, deepcopy
from pathlib import Path

from .generator import build_app_context, build_signal_rows
from .project import save, write_text


def catalog(project):
    rows, _ = build_signal_rows(project)
    if not rows:
        return []
    probe = copy(project)
    refs = [dict(channel=r["channel"], message=r["message"], signal=r["signal"],
                 direction="out" if r["is_tx"] else "in") for r in rows]
    probe.app_bindings = {"signals": [dict(ref, name=f"s{i}") for i, ref in enumerate(refs)]}
    entries = build_app_context(probe, rows)["signals"]
    result = []
    for ref, entry in zip(refs, entries):
        labels = [c["name"][len(entry["name"])+5:] for c in entry.get("enum_constants", [])]
        result.append(dict(ref=ref, type="enum" if labels else entry["type"], values=labels,
                           unit=entry["desc"]["unit"]))
    return result


def editor_data(project):
    options = catalog(project)
    mapping = project.app_bindings or {"signals": []}
    model = deepcopy(mapping.get("_model", {}))
    if "_model" not in mapping and mapping["signals"]:
        for entry in build_app_context(project, build_signal_rows(project)[0])["signals"]:
            spec = dict(type=entry["type"], default=0)
            if entry["kind"] == "enum":
                spec.update(type="enum", values=[c["name"][len(entry["name"])+5:]
                                                for c in entry["enum_constants"]])
            model[entry["name"]] = spec
    for spec in model.values():
        spec["default"] = str(spec.get("default", 0))  # Keep uint64 precision in JS.
    return dict(options=options, model=model, bindings=deepcopy(mapping["signals"]))


def prepare(project, model, bindings):
    if not isinstance(model, dict) or not isinstance(bindings, list):
        raise ValueError("无效的 RTE 配置")
    model = deepcopy(model)
    for name, spec in model.items():
        try:
            spec["default"] = int(str(spec.get("default", 0)))
        except ValueError as exc:
            raise ValueError(f"{name} 的默认值必须是整数") from exc
    project.app_bindings = dict(project.app_bindings or {}, version=1, signals=deepcopy(bindings), _model=model)
    build_app_context(project, build_signal_rows(project)[0])
    return project.app_bindings


def persist(dest, doc, draft, separate=False):
    """Write companion files and roll back earlier writes if a later one fails."""
    if draft is None:
        save(dest, doc)
        return
    dest = Path(dest).resolve()
    mapping = {k: v for k, v in draft.items() if not k.startswith("_")}
    new_binding = separate or not doc.get("app_bindings")
    new_model = new_binding or not mapping.get("model")
    ref = dest.stem + "_bindings.json" if new_binding else doc["app_bindings"]
    binding = (dest.parent / ref).resolve()
    if new_model:
        mapping["model"] = dest.stem + "_signals.json"
    model = (binding.parent / mapping["model"]).resolve()
    if len({model, binding, dest}) != 3:
        raise ValueError("工程、映射和模型文件必须使用不同路径")
    for path, new in ((binding, new_binding), (model, new_model)):
        if new and path.exists():
            raise ValueError(f"文件已存在，请更换工程名以避免覆盖 {path}")
    model_doc = dict(version=1, signals=draft["_model"])
    if "_groups" in draft:
        model_doc["groups"] = draft["_groups"]
    previous = {}
    try:
        for path, data in [(model, model_doc),
                           (binding, mapping), (dest, dict(doc, app_bindings=ref))]:
            previous[path] = path.read_text(encoding="utf-8") if path.exists() else None
            save(path, data)
    except Exception:
        for path, old in reversed(previous.items()):
            if old is None:
                path.unlink(missing_ok=True)
            else:
                write_text(path, old)
        raise
    doc["app_bindings"] = ref
