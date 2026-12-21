"""The EVB traffic test must not touch devices for a help or invalid invocation."""
from contextlib import redirect_stderr, redirect_stdout
import ctypes
from io import StringIO
from pathlib import Path
import runpy
import sys
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / "check_cvm0146_rte.py"


class EvbRteCliTest(unittest.TestCase):
    def test_non_run_invocations_never_open_devices(self):
        for args, code in ((["--help"], 0), ([], 2), (["--unknown"], 2)):
            with self.subTest(args=args), patch.object(sys, "path", [str(SCRIPT.parent), *sys.path]):
                with patch.object(sys, "argv", [str(SCRIPT), *args]):
                    with patch.object(ctypes, "windll", create=True) as dll:
                        with patch("serial.Serial") as serial_port:
                            with redirect_stdout(StringIO()), redirect_stderr(StringIO()):
                                with self.assertRaises(SystemExit) as stopped:
                                    runpy.run_path(str(SCRIPT), run_name="__main__")
                        serial_port.assert_not_called()
                    dll.canlib32.canInitializeLibrary.assert_not_called()
                self.assertEqual(stopped.exception.code, code)
