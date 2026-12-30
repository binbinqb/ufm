"""Load the application-level signal mapping (mini-RTE) file.

The mapping is deliberately a plain JSON file: every entry names one application
signal and points at exactly one DBC signal by (channel, message, signal).
The generator validates the mapping against the parsed DBC before emitting
``app_signals.h/.c``.  Nothing in here knows about a particular product.
"""
import json
from pathlib import Path


def load_bindings(path, read_json=None):
    """Read and shape-check an ``app_bindings`` file."""
    path = Path(path)
    if read_json is None:
        read_json = lambda source: json.loads(source.read_text(encoding="utf-8-sig"))
    try:
        doc = read_json(path)
    except OSError as exc:
        raise ValueError(f"无法读取应用绑定文件 {path}: {exc}") from exc
    except json.JSONDecodeError as exc:
        raise ValueError(f"应用绑定文件不是合法 JSON {path}: {exc}") from exc
    if not isinstance(doc, dict) or doc.get("version") != 1 or not isinstance(doc.get("signals"), list):
        raise ValueError("应用绑定文件需要 version=1 和 signals 数组")
    compact_tx = doc.get("compact_tx", False)
    if type(compact_tx) is not bool:
        raise ValueError("compact_tx must be a boolean")
    if "tx_group_raw" in doc and "model" not in doc:
        raise ValueError("tx_group_raw requires a signal model")
    if compact_tx and "model" not in doc:
        raise ValueError("compact_tx requires a signal model")
    if "model" in doc:
        if not isinstance(doc["model"], str):
            raise ValueError("model must be a JSON path")
        try:
            model = read_json(path.parent / doc["model"])
        except OSError as exc:
            raise ValueError(str(exc)) from exc
        if not isinstance(model, dict) or model.get("version") != 1 or not isinstance(model.get("signals"), dict):
            raise ValueError("model requires version 1 and a signals object")
        doc["_model"] = model["signals"]
        if "groups" in model:
            doc["_groups"] = model["groups"]
    return doc
