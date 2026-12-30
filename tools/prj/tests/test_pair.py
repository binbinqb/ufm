"""离线验证版本、配套与冻结镜像。"""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "build"))
import check_pair as pair


class PairTest(unittest.TestCase):
    def test_build(self):
        for role in ("bootloader", "app"):
            record = bytes(range(48))
            report = {"pair": {"version_record_schema": 4}, "build": "0c0d0e0f"}
            with patch.object(pair, "verify_record", return_value=record):
                offset = pair.layout()[0]
                binary = bytes(offset) + record
                pair.check_build(None, binary, role, report)
                with self.assertRaisesRegex(ValueError, "BIN/HEX"):
                    pair.check_build(None, binary[:-1], role, report)
                for bad in (None, "", "00", "00000000"):
                    report["build"] = bad
                    with self.assertRaisesRegex(ValueError, "build ID"):
                        pair.check_build(None, binary, role, report)

    def test_frozen_pair(self):
        def report(digest):
            inputs = dict.fromkeys(pair.PAIR_INPUTS[4:], "a" * 64)
            inputs.update(dict.fromkeys(pair.SHARED_PROTOCOL_INPUTS, digest))
            return {"payload": {"sha256": digest}, "layout": "v1",
                    "pair": {"inputs": inputs, "schema": 2, "handoff": [1],
                             "version_record_schema": 1, "can0": {"baud": 500000}}}

        boot, app = report("b" * 64), report("c" * 64)
        with self.assertRaisesRegex(ValueError, "inputs"):
            pair.check_contract(boot, app)
        with tempfile.TemporaryDirectory() as folder:
            evidence = Path(folder) / "regression.json"
            data = {"schema": "ufm-pair-regression-v1", "result": "PASS", "rounds": 100}
            for role, item in (("app", app), ("bootloader", boot)):
                data[role] = item["payload"]["sha256"]
                data[role + "_inputs"] = item["pair"]["inputs"]
            evidence.write_text(json.dumps(data))
            pair.check_contract(boot, app, evidence)
            for field, value in (("app", "d" * 64), ("bootloader", "e" * 64),
                                 ("result", "FAIL"), ("rounds", 0), ("app_inputs", {})):
                evidence.write_text(json.dumps({**data, field: value}))
                with self.assertRaises(ValueError):
                    pair.check_contract(boot, app, evidence)
            evidence.write_text(json.dumps(data))
            app["pair"]["can0"]["baud"] = 250000
            with self.assertRaisesRegex(ValueError, "can0"):
                pair.check_contract(boot, app, evidence)
