"""Publish one generator-owned batch. Build or edit only while generation is idle."""
import hashlib
import json
import os
from pathlib import Path
import stat


TRANSACTION = ".can-dbc-transaction"


def output_path(path):
    """Keep the configured destination lexical; reject links instead of following them."""
    absolute = Path(os.path.abspath(path))
    if absolute.resolve() != absolute:
        raise ValueError(f"Refusing redirected output path {absolute}")
    for part in (absolute, *absolute.parents):
        try:
            info = part.lstat()
        except FileNotFoundError:
            continue
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError(f"Refusing redirected output path {part}")
    return absolute


def require_idle(output):
    latest = output / TRANSACTION
    if os.path.lexists(latest):
        raise ValueError(f"Output batch active or incomplete: {latest}; see DBC-07 recovery instructions")


def _new_file(path, data):
    with path.open("xb") as stream:
        stream.write(data)


def _digest(data):
    return hashlib.sha256(data).hexdigest()


def _prepare(output, tx, changes, files):
    """Prepare all new bytes and recovery copies before exposing READY."""
    entries = []
    for index, name in enumerate(changes):
        target = output / name
        old_hash = new_hash = None
        if target.exists():
            old = target.read_bytes()
            old_hash = _digest(old)
            _new_file(tx / f"{index}.old", old)
        if name in files:
            new = files[name].encode("utf-8")
            new_hash = _digest(new)
            _new_file(tx / f"{index}.new", new)
        entries.append({"name": name, "old": old_hash, "new": new_hash})
    _new_file(tx / "plan.json", json.dumps(entries, indent=2).encode("utf-8"))
    _new_file(tx / "READY", b"")
    return entries


def _publish(target, staged, entry):
    if entry["new"] is None:
        target.unlink()
    else:
        target.parent.mkdir(parents=True, exist_ok=True)
        staged.replace(target)


def _restore(target, backup, previous):
    """Keep the backup itself intact if a later rollback operation fails."""
    if previous is None:
        target.unlink(missing_ok=True)
        return
    if target.is_file() and _digest(target.read_bytes()) == previous:
        return
    data = backup.read_bytes()
    if _digest(data) != previous:
        raise OSError(f"Damaged recovery copy: {backup}")
    scratch = backup.with_suffix(".restore")
    _new_file(scratch, data)
    scratch.replace(target)


def _cleanup(tx, count):
    """Delete only files created by this transaction, never an output subtree."""
    for index in range(count):
        for suffix in ("new", "old", "restore"):
            (tx / f"{index}.{suffix}").unlink(missing_ok=True)
    for name in ("plan.json", "COMPLETE"):
        (tx / name).unlink(missing_ok=True)
    tx.rmdir()


def publish(output, files, find_changes):
    """Serialize cooperating writers. Individual replaces are not an atomic tree swap."""
    output.mkdir(parents=True, exist_ok=True)
    tx = output / TRANSACTION
    try:
        tx.mkdir()
    except FileExistsError:
        require_idle(output)
        raise
    changes = []
    try:
        # Repeat the preflight under ownership: a prior producer may have finished.
        changes = find_changes()
        if changes:
            entries = _prepare(output, tx, changes, files)
            attempted = 0
            try:
                for index, entry in enumerate(entries):
                    attempted = index + 1
                    target = output / entry["name"]
                    _publish(target, tx / f"{index}.new", entry)
            except Exception:
                for index in reversed(range(attempted)):
                    entry = entries[index]
                    _restore(output / entry["name"], tx / f"{index}.old", entry["old"])
                (tx / "READY").rename(tx / "COMPLETE")
                raise
            (tx / "READY").rename(tx / "COMPLETE")
    except Exception as exc:
        if (tx / "READY").exists():
            raise OSError(f"DBC batch incomplete: {exc}; preserve {tx} for offline recovery") from exc
        raise
    finally:
        # READY must outlive failed rollback or interruption; ordinary callers refuse it.
        if not (tx / "READY").exists():
            _cleanup(tx, len(changes))
    return changes
