"""Exercise the desktop bridge using real product models and isolated project files."""
import copy
import shutil
import tempfile
import unittest
from pathlib import Path

from can_dbc.gui import WebApi
from can_dbc.session import Session


ROOT = Path(__file__).resolve().parents[3]
EVB = ROOT / "src/tasks/cvm0146_evb/config/cvm0146_evb.json"
BODY = ROOT / "project/evb_body_demo/config/evb_body_demo.json"
LAMP = ROOT / "project/turn_lamp/config/turn_lamp.json"


class TestGroupEditor(unittest.TestCase):
    def open_copy(self, source):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        folder = Path(temp.name) / "config"
        shutil.copytree(source.parent, folder)
        session = Session(folder / source.name)
        return session, WebApi(session)

    def test_catalog_and_preview_use_real_generator_without_writes(self):
        for path, name in [(EVB, "actuator_cmd"), (EVB, "actuator_state"),
                           (BODY, "button_event")]:
            with self.subTest(group=name):
                s, api = self.open_copy(path)
                saved = {p.name: p.read_bytes() for p in s.path.parent.iterdir() if p.is_file()}
                data = api.group_data()
                spec = data["groups"][name]
                result = api.edit_group(name, name, spec, data["raw"].get(name, []), True)
                files = s.preview()
                self.assertIn("rte/app_signals.h", result["files"])
                self.assertIn("rte_comm.c", result["files"])
                for f, contents in result["files"].items():
                    self.assertEqual(contents, files[f], f)
                self.assertFalse(s.dirty)
                self.assertIsNone(s.rte_draft)
                self.assertEqual(saved, {p.name: p.read_bytes() for p in s.path.parent.iterdir()
                                         if p.is_file()})

    def test_rename_delete_and_create_preserve_binding_ownership(self):
        s, api = self.open_copy(EVB)
        initial = api.group_data()
        old = initial["groups"]["actuator_state"]
        raw = initial["raw"]["actuator_state"]
        self.assertEqual(raw, ["StateChecksum"])
        before = s.preview()
        self.assertNotIn("error", api.edit_group("actuator_state", "next_state", old, raw, False))
        self.assertEqual(api.group_data()["raw"], {"next_state": raw})
        self.assertNotIn("error", api.edit_group("next_state", "", None, [], False))
        self.assertFalse(api.group_data()["raw"])
        self.assertNotIn("error", api.edit_group(None, "actuator_state", old, raw, False))
        self.assertTrue(s.save_current())
        self.assertEqual(before, Session(s.path).preview())
        self.assertEqual(api.group_data()["groups"], initial["groups"])

    def test_rejected_edits_leave_prior_draft_unchanged(self):
        s, api = self.open_copy(EVB)
        initial = api.group_data()
        spec = initial["groups"]["actuator_state"]
        raw = initial["raw"]["actuator_state"]
        self.assertNotIn("error", api.edit_group("actuator_state", "renamed", spec, raw, False))
        saved = copy.deepcopy(s.rte_draft)
        cases = [
            ("actuator_cmd", spec, raw), ("renamed", dict(spec, producer="bad name"), raw),
            ("renamed", dict(spec, members=spec["members"][:-1]), raw),
            ("renamed", dict(spec, members=spec["members"] + [spec["members"][0]]), raw),
            ("renamed", dict(spec, members=["unknown"]), raw),
            ("renamed", dict(spec, on_reject="drop"), raw), ("renamed", spec, []),
            ("renamed", spec, ["BogusChecksum"]),
            ("renamed", dict(spec, members=["outputs_enabled"]), raw),
        ]
        for name, bad, raw_fields in cases:
            with self.subTest(group=name, fields=raw_fields, bad=bad):
                self.assertIn("error", api.edit_group("renamed", name, bad, raw_fields, False))
                self.assertEqual(saved, s.rte_draft)
        r = initial["groups"]["actuator_cmd"]
        mixed = dict(r, members=r["members"] + ["tester_authority"])
        self.assertIn("error", api.edit_group("actuator_cmd", "actuator_cmd", mixed, [], True))
        self.assertEqual(saved, s.rte_draft)

    def test_event_save_as_and_revalidation_after_timing_edit(self):
        s, api = self.open_copy(BODY)
        spec = api.group_data()["groups"]["button_event"]
        old_files = s.preview()
        self.assertIn("error", api.edit_group("button_event", "button_event", spec, ["ButtonId"], True))
        self.assertNotIn("error", api.edit_group("button_event", "button_press", spec, [], False))
        dest = s.path.with_name("bench.json")
        original = s.path
        self.assertTrue(s.save_as_path(dest), s.status_text)
        self.assertEqual(Session(original).preview(), old_files)
        saved = {p: p.read_bytes() for p in (dest, dest.with_name("bench_signals.json"),
                                               dest.with_name("bench_bindings.json"))}
        self.assertIn("button_press", Session(dest).group_data()["groups"])
        s.set_message(0, "ButtonEvent", "period_ms", 20)
        self.assertFalse(s.save_current())
        self.assertFalse(s.save_as_path(dest.with_name("bad.json")))
        self.assertFalse(dest.with_name("bad.json").exists())
        self.assertEqual(saved, {p: p.read_bytes() for p in saved})

    def test_rx_subset_and_non_grouped_product(self):
        s, api = self.open_copy(EVB)
        spec = dict(direction="in", members=["load0_request", "load1_request"])
        self.assertNotIn("error", api.edit_group(None, "left_pair", spec, [], False))
        self.assertEqual(api.group_data()["groups"]["left_pair"], spec)
        s, api = self.open_copy(LAMP)
        self.assertEqual(api.group_data()["groups"], {})
        self.assertFalse(s.dirty)


if __name__ == "__main__":
    unittest.main()
