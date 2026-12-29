from copy import deepcopy
from pathlib import Path
import tempfile
import unittest

from can_dbc.hardware import preview
from can_dbc.gui import WebApi
from can_dbc.project import load
from can_dbc.session import Session


ROOT = Path(__file__).resolve().parents[3]
EVB = ROOT / "src/tasks/cvm0146_evb/config/cvm0146_evb.json"
SPARSE = Path(__file__).parent / "product_b/project.json"


class HardwarePreviewTest(unittest.TestCase):
    def test_exact_and_merged(self):
        doc = load(EVB)
        original = deepcopy(doc)
        default = preview(doc, EVB)["ports"][0]
        self.assertEqual((default["rx"], default["tx"], default["rules"]), (6, 5, 6))
        rows = preview(doc, EVB, 5)["ports"][0]["rows"]
        rx = [r for r in rows if r["direction"] == "rx"]
        self.assertEqual([r["id"] for r in rx[:2]], [0x7df, 0x7e0])
        self.assertEqual([r["mailbox"] for r in rx], [0, 1, 2, 2, 3, 4])
        rules = {(r["base"], r["mask"]) for r in rx if not r["extended"]}
        self.assertIn((0x100, 0x7ef), rules)
        for identifier in range(2048):
            matches = sum(identifier & mask == base for base, mask in rules)
            self.assertEqual(matches, int(identifier in (0x100, 0x110, 0x7df, 0x7e0)))
        self.assertTrue(all(r["mask"] == 0x1fffffff for r in rx if r["extended"]))
        self.assertEqual(original, doc)

    def test_budget_failure_keeps_ids_without_assignment(self):
        result = preview(load(EVB), EVB, 4)
        self.assertFalse(result["valid"])
        port = result["ports"][0]
        self.assertEqual(port["rx"], 6)
        self.assertTrue(all(r["mailbox"] is None for r in port["rows"] if r["direction"] == "rx"))
        for budget in (0, 17, True, 2.5):
            with self.assertRaises(ValueError):
                preview(load(EVB), EVB, budget)

    def test_sparse_and_unsaved_tx_only(self):
        session = Session(SPARSE)
        api = WebApi(session)
        ports = api.hardware(16, "auto")["ports"]
        self.assertEqual([(p["rx"], p["tx"]) for p in ports], [(2, 1), (0, 0), (0, 0), (1, 1)])
        self.assertEqual([r["id"] for r in ports[3]["rows"]], [0x315, 0x316])
        session.doc["buses"][0]["messages"]["ProductBCommand"]["direction"] = "off"
        doc = deepcopy(session.doc)
        port = api.hardware(16, "off")["ports"][3]
        self.assertEqual((port["rules"], port["tx"]), (0, 1))
        self.assertEqual(session.doc, doc)

    def test_no_direction_from_reserved_ids(self):
        doc = load(EVB)
        moved = EVB.with_name("copy.json")
        self.assertTrue(preview(doc, moved)["diagnostics"])
        del doc["hardware_profile"]
        result = preview(doc, moved)
        self.assertFalse(result["diagnostics"])
        self.assertEqual(result["ports"][0]["rx"], 4)
        self.assertEqual(preview(doc, moved, uds="evb")["ports"][0]["rx"], 6)

    def test_apply_budget(self):
        from can_dbc.hardware_export import render_product
        session = Session(EVB)
        api = WebApi(session)
        original = deepcopy(session.doc)
        for budget in (4, 0, True, 17):
            self.assertTrue(api.apply_rx_budget(budget)["state"]["status"]["error"])
            self.assertEqual(session.doc, original)
            self.assertFalse(session.dirty)
        state = api.apply_rx_budget(5)["state"]
        self.assertEqual(state["rxBudget"], 5)
        self.assertTrue(state["dirty"])
        self.assertEqual(preview(session.doc, EVB)["ports"][0]["rules"], 5)
        files = render_product(session._plan())
        self.assertIn("CAN0_FILTER_COUNT 5U", files["can_cfg.h"])
        self.assertIn("0x7EFU", files["can_cfg.c"])
        self.assertIn("CANIF_CFG_ROUTE_COUNT 8U", files["canif_tables.h"])
        self.assertTrue(api.apply_rx_budget(4)["state"]["status"]["error"])
        self.assertEqual(session.doc["rx_budget"], 5)
        for path in (SPARSE, ROOT / "project/turn_lamp/config/turn_lamp.json"):
            other = Session(path)
            self.assertTrue(WebApi(other).apply_rx_budget(5)["state"]["status"]["error"])
            self.assertFalse(other.dirty)

    def test_budget_round_trip(self):
        from can_dbc.generator import generate
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            session = Session(EVB)
            session.set_output_folder(root / "generated")
            session.apply_rx_budget(5)
            self.assertTrue(session.save_as_path(root / "copy.json"))
            reopened = Session(root / "copy.json")
            self.assertEqual(reopened.snapshot()["rxBudget"], 5)
            self.assertEqual(preview(reopened.doc, reopened.path)["ports"][0]["rules"], 5)
            self.assertTrue(reopened.build(), reopened.status_text)
            self.assertEqual(generate(reopened._plan(), check=True), [])
            header = (root / "generated/can_cfg.h").read_text(encoding="utf-8")
            self.assertIn("CAN0_FILTER_COUNT 5U", header)
            self.assertIn("CAN_CFG_DIAG_PHYS", header)
            self.assertFalse(reopened.dirty)

    def test_controller_round_trip(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            session = Session(EVB)
            api = WebApi(session)
            original = deepcopy(session.doc)
            for key, bad in (("baud", 0), ("irq_priority", True), ("sample_point", 80),
                             ("tx_mailboxes", 17), ("stb", "PC2")):
                self.assertTrue(api.set_controller(1, key, bad)["state"]["status"]["error"])
                self.assertEqual(session.doc, original)
                self.assertFalse(session.dirty)
            for key, value in (("baud", 250000), ("sample_point", 8000),
                               ("tx_mailboxes", 8), ("irq_priority", 3)):
                self.assertTrue(api.set_controller(1, key, value)["state"]["dirty"])
            session.set_output_folder(root / "generated")
            self.assertTrue(session.save_as_path(root / "copy.json"))
            reopened = Session(root / "copy.json")
            ports = WebApi(reopened).hardware(16, "auto")["ports"]
            self.assertEqual(ports[0]["controller"]["baud"], 500000)
            self.assertEqual(ports[1]["controller"]["baud"], 250000)
            self.assertTrue(reopened.build(), reopened.status_text)
            header = (root / "generated/can_cfg.h").read_text(encoding="utf-8")
            self.assertEqual(header.count(".baud = 250000U, .sample_point = 8000U"), 2)
            self.assertEqual(header.count(".tx_mailboxes = 8U, .irq_priority = 3U"), 2)
            self.assertIn("TX MB16..23 shared", header)
            self.assertNotIn("controller", session.doc["buses"][0])

    def test_replace_dbc_preserves_channel_settings(self):
        session = Session(EVB)
        session.set_controller(0, "baud", 250000)
        session.set_controller(0, "tx_mailboxes", 8)
        session.set_bus_field(0, "timeout_ms", 700)
        session.set_message(0, "EvbActuatorCmd", "timeout_ms", 333)
        old = deepcopy(session.doc)
        source = EVB.parent / old["buses"][0]["dbc"]
        self.assertTrue(session.replace_dbc(0, source))
        self.assertEqual(session.doc, old)
        with tempfile.TemporaryDirectory() as folder:
            other = Path(folder) / "new.dbc"
            other.write_bytes(source.read_bytes())
            self.assertFalse(session.replace_dbc(0, other))
            self.assertEqual(session.doc, old)
            self.assertTrue(session.replace_dbc(0, other, confirm=lambda report: True))
            bus = session.doc["buses"][0]
            for key in ("controller", "channel", "reserved_ids", "timeout_ms", "node"):
                self.assertEqual(bus[key], old["buses"][0][key])
            self.assertEqual(bus["messages"], old["buses"][0]["messages"])
            self.assertEqual(session.doc["buses"][1], old["buses"][1])
            self.assertIn(".baud = 250000U", session.preview()["can_cfg.h"])

    def test_candidate_and_product_constraints(self):
        lamp = ROOT / "project/turn_lamp/config/turn_lamp.json"
        session = Session(lamp)
        api = WebApi(session)
        session.set_message(0, "TurnLampStatus", "direction", "rx")
        before = deepcopy(session.doc)
        result = api.hardware(16, "auto")
        self.assertTrue(result["valid"])
        self.assertIn("TurnLamp", result["productError"])
        self.assertEqual(session.doc, before)
        session.set_message(0, "TurnLampStatus", "direction", "tx")
        self.assertNotIn("productError", api.hardware(16, "auto"))
        evb = WebApi(Session(EVB))
        trial = evb.hardware(4, "auto")
        self.assertFalse(trial["valid"])
        self.assertNotIn("productError", trial)
        # 反向检查：试算可以成功，但正式预算仍然不够。
        low = Session(EVB)
        low.doc["rx_budget"] = 4
        api = WebApi(low)
        result = api.hardware(5, "auto")
        self.assertTrue(result["valid"])
        self.assertIn("CAN0", result["productError"])
        api.apply_rx_budget(5)
        self.assertNotIn("productError", api.hardware(5, "auto"))

    def test_other_products(self):
        for product in ("evb_body_demo", "turn_lamp"):
            path = ROOT / f"project/{product}/config/{product}.json"
            result = preview(load(path), path)
            self.assertTrue(result["valid"])
            self.assertFalse(result["diagnostics"])
            self.assertEqual(len(result["ports"]), 4)
