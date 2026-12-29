"""DBC replacement GUI bridge: choosing and accepting are separate commands."""
from pathlib import Path
import unittest
from unittest.mock import Mock

from can_dbc.gui import DBC_TYPES, WebApi
from can_dbc.session import Session


ROOT = Path(__file__).resolve().parents[3]
EVB = ROOT / "src/tasks/cvm0146_evb/config/cvm0146_evb.json"


class DbcReviewGuiTests(unittest.TestCase):
    def setUp(self):
        self.session = Session(EVB)
        self.api = WebApi(self.session)
        self.path = EVB.parent / "candidate.dbc"
        self.audit = {
            "path": str(self.path), "oldPath": "old.dbc",
            "channel": 0, "node": "EVB", "changes": [], "errors": [],
            "samePath": False, "token": "audit-token", "requiresMappingReview": True,
        }
        self.session.preview_dbc = Mock(return_value=self.audit)
        self.session.accept_dbc = Mock(return_value=True)
        self.api._pick_file = Mock(return_value=self.path)

    def test_pick_only_previews(self):
        self.assertEqual(self.api.replace_dbc(0), {"audit": self.audit})
        self.api._pick_file.assert_called_once_with(DBC_TYPES)
        self.session.preview_dbc.assert_called_once_with(0, self.path)
        self.session.accept_dbc.assert_not_called()
        self.assertFalse(self.session.dirty)

    def test_cancelled_picker_never_previews(self):
        self.api._pick_file.return_value = None
        self.assertEqual(self.api.replace_dbc(0), {})
        self.session.preview_dbc.assert_not_called()
        self.session.accept_dbc.assert_not_called()

    def test_accept_forwards_semantic_review(self):
        reply = self.api.accept_dbc(0, str(self.path), "audit-token", True)
        self.assertTrue(reply["accepted"])
        self.session.accept_dbc.assert_called_once_with(0, str(self.path), "audit-token", True)

    def test_rejected_accept_preserves_failure(self):
        self.session.accept_dbc.return_value = False
        reply = self.api.accept_dbc(0, str(self.path), "stale-token")
        self.assertFalse(reply["accepted"])
        self.session.accept_dbc.assert_called_once_with(0, str(self.path), "stale-token", False)

    def test_preview_exception_is_reported_without_accept(self):
        self.session.preview_dbc.side_effect = ValueError("invalid DBC")
        reply = self.api.replace_dbc(0)
        self.assertTrue(reply["state"]["status"]["error"])
        self.assertIn("invalid DBC", reply["state"]["status"]["text"])
        self.session.accept_dbc.assert_not_called()


if __name__ == "__main__":
    unittest.main()
