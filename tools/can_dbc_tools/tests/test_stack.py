from copy import deepcopy
from pathlib import Path
import unittest

from can_dbc.gui import WebApi
from can_dbc.hardware_export import render_product
from can_dbc.project import plan
from can_dbc.session import Session


BODY = Path(__file__).resolve().parents[3] / "project/evb_body_demo/config/evb_body_demo.json"


class StackTest(unittest.TestCase):
    def setUp(self):
        self.session = Session(BODY)
        self.api = WebApi(self.session)
        self.cfg = self.api.hardware(16, "auto")["ports"][0]["stack"]

    def test_atomic_matrix_and_parameters(self):
        self.cfg.update(probe_user="POWER", stop_budget_ms=55)
        self.cfg["nm"].update(tx_id=0x555, rx_id=0x556, cycle_ms=80, local_node=7)
        state = self.api.set_stack(0, self.cfg)["state"]
        self.assertTrue(state["dirty"])
        result = self.api.hardware(16, "auto")
        self.assertEqual(result["ports"][0]["rx"], 1)
        self.assertEqual(result["probe"]["rx"], 2)
        files = render_product(plan(self.session.doc, BODY.parent))
        header = files["can_cfg.h"]
        for token in ("CAN0_PROBE_USER COM_M_USER_POWER", "CAN0_STOP_BUDGET_MS 55U",
                      "CAN0_NM_LOCAL_NODE 7U", "CAN0_NM_CYCLE_MS 80U",
                      "CAN0_NM_TX_ID CAN0_TX_STD_555"):
            self.assertIn(token, header)
        self.assertIn(".cid = CAN0_RX_STD_556", files["canif_cfg.c"])
        self.assertIn(".cid = 0x556U", files["can_cfg.c"])
        self.assertNotIn("CAN0_RX_STD_511", header)

    def test_rejected_changes_do_not_mutate_session(self):
        original = deepcopy(self.session.doc)
        for change in ({"rx_id": 0x120}, {"tx_id": 0x180}, {"rx_id": 0x7df},
                       {"rx_id": 0x800}, {"tx_id": 0x511}, {"cycle_ms": True},
                       {"cycle_ms": 401}, {"quiet_ms": 100}, {"prepare_ms": 0}, {"prepare_ms": 4000},
                       {"local_node": 17}, {"peer_node": 256}, {"unknown": 1}):
            cfg = deepcopy(self.cfg)
            cfg["nm"].update(change)
            with self.subTest(change=change):
                self.assertTrue(self.api.set_stack(0, cfg)["state"]["status"]["error"])
        for change in ({"transceiver": "TJA1043"}, {"stop_budget_ms": 0}, {"probe_user": "DBG"}):
            self.assertTrue(self.api.set_stack(0, dict(self.cfg, **change))["state"]["status"]["error"])
        self.assertTrue(self.api.set_stack(1, self.cfg)["state"]["status"]["error"])
        self.assertFalse(self.session.dirty)
        self.assertEqual(original, self.session.doc)

    def test_budget_covers_bench(self):
        self.cfg["nm"]["rx_id"] = 0x511
        self.assertTrue(self.api.apply_rx_budget(1)["state"]["status"]["error"])
        self.assertFalse(self.session.dirty)
