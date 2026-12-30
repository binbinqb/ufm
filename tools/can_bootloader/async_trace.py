"""Bounded CAN log. Only the writer thread touches the file after open."""
from pathlib import Path
from queue import Empty, Full, Queue
from threading import Thread
from time import perf_counter_ns


class AsyncTrace:
    def __init__(self, path: Path | None, capacity: int = 16384):
        if capacity < 1:
            raise ValueError("日志队列容量必须为正数")
        self.path = path
        self.queue = Queue(capacity)
        self.error = None
        self.written = 0
        self.thread = Thread(target=self._write, name="CAN trace")

    def __enter__(self):
        if self.path is not None:
            self.file = self.path.open("x", encoding="utf-8")
            try:
                self.thread.start()
            except Exception:
                self.file.close()
                raise
        return self

    def push(self, line: str):
        # Never block the ISO-TP receive thread on disk or let a logger error kill it.
        if self.path is None or self.error is not None:
            return
        try:
            self.queue.put_nowait((perf_counter_ns(), line))
        except Full:
            self.error = BufferError("CAN 日志队列已满")

    def _write(self):
        batch = []
        try:
            while True:
                try:
                    item = self.queue.get(timeout=0.1)
                except Empty:
                    item = ()
                if item:
                    stamp, line = item
                    batch.append(f"{stamp} {line}\n")
                if batch and (not item or len(batch) >= 128):
                    self.file.writelines(batch)
                    self.file.flush()
                    self.written += len(batch)
                    batch.clear()
                if item is None:
                    break
        except Exception as exc:
            self.error = exc

    def __exit__(self, *exc):
        if self.path is None:
            return
        # The session has stopped both producers. A failed writer may leave a full queue.
        while self.thread.is_alive():
            try:
                self.queue.put(None, timeout=0.1)
                break
            except Full:
                continue
        self.thread.join()
        self.file.close()
        if self.error is not None:
            raise OSError(f"日志不完整，已写入 {self.written} 条。{self.error}") from self.error
