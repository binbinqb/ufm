"""CAN trace persistence and failure handling."""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch

from async_trace import AsyncTrace


class TraceTests(TestCase):
    def test_batch_tail_and_exclusive_creation(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "trace.txt"
            with AsyncTrace(path) as log:
                for i in range(11500):
                    log.push(str(i))
            self.assertEqual(log.written, 11500)
            self.assertEqual([int(x.split()[1]) for x in path.read_text().splitlines()], list(range(11500)))
            with self.assertRaises(FileExistsError), AsyncTrace(path):
                pass

    def test_session_failure_drains_tail(self):
        with TemporaryDirectory() as directory:
            with self.assertRaises(ValueError), AsyncTrace(Path(directory) / "trace.txt") as log:
                log.push("FC")
                raise ValueError("session aborted")
            self.assertEqual(log.written, 1)

    def test_overflow_is_reported(self):
        with TemporaryDirectory() as directory:
            with self.assertRaises(OSError), AsyncTrace(Path(directory) / "trace.txt", 1) as log:
                from queue import Full
                with patch.object(log.queue, "put_nowait", side_effect=Full):
                    log.push("FC")
            self.assertFalse(log.thread.is_alive())

    def test_disk_error_is_reported(self):
        with patch.object(Path, "open") as stream:
            stream.return_value.writelines.side_effect = OSError("full")
            with self.assertRaises(OSError), AsyncTrace(Path("unused")) as log:
                log.push("FC")
            self.assertFalse(log.thread.is_alive())
            stream.return_value.close.assert_called_once()
