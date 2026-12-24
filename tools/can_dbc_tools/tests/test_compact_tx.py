"""Verify compact TX selection without changing the legacy generation path."""
from copy import deepcopy
import json
from pathlib import Path
import tempfile
import unittest

from can_dbc.generator import render
from can_dbc.mapping import load_bindings
from can_dbc.project import load, plan


ROOT = Path(__file__).resolve().parents[3]
CONFIG = ROOT / "project/turn_lamp/config"


class TestCompactTx(unittest.TestCase):
    def setUp(self):
        self.plan = plan(load(CONFIG / "turn_lamp.json"), CONFIG)

    def test_complete_identity_snapshot(self):
        files = render(self.plan)
        binding = files["dbc_binding_can0.c"]
        self.assertIn("snapshot;", binding)
        self.assertNotIn("snapshot = can0_turn_lamp", binding)
        self.assertEqual(binding.count(" = snapshot;"), 2)
        adapter = files["rte_comm.c"]
        self.assertNotIn("static const uint32_t codes[]", adapter)
        self.assertEqual(adapter.count("if (value >= 4u)"), 3)
        self.assertEqual(adapter.count("if (value >= 2ULL)"), 4)
        self.assertIn("left_voltage_mv_value", adapter)

    def test_opt_in_and_native_codec_body(self):
        compact = render(self.plan)
        legacy = deepcopy(self.plan)
        legacy.app_bindings["compact_tx"] = False
        disabled = render(legacy)
        del legacy.app_bindings["compact_tx"]
        self.assertEqual(render(legacy), disabled)
        self.assertEqual(set(compact), set(disabled))
        changed = {name for name in compact if compact[name] != disabled[name]}
        self.assertEqual(changed, {"dbc_binding_can0.c", "dbc_bindings.c",
                                  "dbc_generated_can0.c", "rte_comm.c"})
        marker = "/**\n * @file dbc_generated_can0.c"
        self.assertEqual(compact["dbc_generated_can0.c"].split(marker, 1)[1],
                         disabled["dbc_generated_can0.c"].split(marker, 1)[1])

    def test_partial_mapping_preserves_raw(self):
        partial = deepcopy(self.plan)
        partial.app_bindings["signals"] = [
            item for item in partial.app_bindings["signals"]
            if item["name"] != "left_voltage_mv"]
        files = render(partial)
        binding = files["dbc_binding_can0.c"]
        self.assertIn("snapshot = can0_turn_lamp_voltage;", binding)
        self.assertNotIn("snapshot = can0_turn_lamp_status;", binding)

    def test_enum_permutation_preserves_mapping(self):
        permuted = deepcopy(self.plan)
        for item in permuted.app_bindings["signals"]:
            if item["name"] == "left_status":
                item["raw_values"] = ["ON", "OFF", "FAULT", "INVALID"]
        files = render(permuted)
        self.assertIn("snapshot = can0_turn_lamp_status;", files["dbc_binding_can0.c"])
        self.assertIn("{ 1, 0, 2, 3 }", files["rte_comm.c"])
        self.assertNotIn("snapshot = can0_turn_lamp_voltage;", files["dbc_binding_can0.c"])

    def test_invalid_option(self):
        for value in (1, 0, "true", None, [], {}):
            with self.subTest(value=value):
                candidate = deepcopy(self.plan)
                candidate.app_bindings["compact_tx"] = value
                with self.assertRaisesRegex(ValueError, "compact_tx must be a boolean"):
                    render(candidate)
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / "binding.json"
            for value in (1, "true", True):
                path.write_text(json.dumps({"version": 1, "signals": [], "compact_tx": value}),
                                encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "compact_tx"):
                    load_bindings(path)
        candidate = deepcopy(self.plan)
        del candidate.app_bindings["_model"]
        with self.assertRaisesRegex(ValueError, "compact_tx requires a signal model"):
            render(candidate)
