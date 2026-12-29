"""DBC replacement must audit meaning and validate the candidate before changing the draft."""
from copy import deepcopy
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

from can_dbc.session import Session
from evb_matrix_fixture import CONFIG, replace_one


class TestDbcReplacement(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name) / "config"
        shutil.copytree(CONFIG, self.folder)
        self.path = self.folder / "cvm0146_evb.json"
        self.session = Session(self.path)
        self.old_path = self.folder / self.session.doc["buses"][0]["dbc"]
        self.old = self.old_path.read_text(encoding="utf-8-sig")
        self.new_path = self.folder / "replacement.dbc"

    def variant(self, old=None, new=None, frame_id=None):
        text = self.old
        if old is not None:
            text = replace_one(text, old, new)
        if frame_id is not None:
            text = re.sub(r'(?m)^((?:BO_|CM_ (?:BO_|SG_)|BA_ "[^"]+" (?:BO_|SG_)|VAL_) )256(?= )',
                          lambda m: m.group(1) + str(frame_id), text)
        self.new_path.write_text(text, encoding="utf-8")
        return self.new_path

    def snapshot(self):
        s = self.session
        return (deepcopy(s.doc), deepcopy(s.rte_draft), s.dirty, s.fresh, s.bus_index,
                {p.name: p.read_bytes() for p in self.folder.iterdir() if p.is_file()})

    def preview(self, path):
        before = self.snapshot()
        report = self.session.preview_dbc(0, path)
        self.assertEqual(self.snapshot(), before)
        return report

    def accept(self, report, reviewed=False):
        return self.session.accept_dbc(0, self.new_path, report["token"],
                                       mapping_reviewed=reviewed)

    def assert_affected(self, report, subject, affected):
        rows = [r for r in report["changes"] if subject in r["subject"]]
        self.assertTrue(rows, report)
        self.assertIn(affected, json.dumps([r["affected"] for r in rows]))

    def test_wire_only_change_keeps_overrides_and_app_interface(self):
        s = self.session
        before_headers = {p: c for p, c in s.preview().items()
                          if p in ("rte/app_signals.h", "rte/rte_types.h")}
        s.set_message(0, "EvbActuatorCmd", "timeout_ms", 333)
        s.set_message(0, "EvbActuatorCmd", "period_ms", 70)
        s.set_message(0, "EvbActuatorCmd", "direction", "rx")
        before = self.snapshot()
        report = self.preview(self.variant(" SG_ Load0Request : 0|2@1+",
                                           " SG_ Load0Request : 58|2@1+", frame_id=261))
        self.assertFalse(report["errors"], report)
        self.assertFalse(report["requiresMappingReview"], report)
        self.assert_affected(report, "Load0Request", "load0_request")
        self.assertTrue(self.accept(report), s.status_text)
        expect = deepcopy(before[0])
        expect["buses"][0]["dbc"] = s.doc["buses"][0]["dbc"]
        self.assertEqual(s.doc, expect)
        self.assertTrue(s.dirty)
        self.assertEqual(s.rte_draft, before[1])
        self.assertEqual({p: c for p, c in s.preview().items() if p in before_headers},
                         before_headers)
        self.assertEqual(self.snapshot()[-1][self.path.name], before[-1][self.path.name])

    def test_reversed_enum_and_unit_change_require_mapping_review(self):
        cases = [
            ('VAL_ 256 Load0Request 0 "Off" 1 "On"',
             'VAL_ 256 Load0Request 0 "On" 1 "Off"', "Load0Request", "load0_request"),
            ('[100|10000] "ms"  EVB', '[100|10000] "s"  EVB',
             "BlinkPeriodMs", "blink_period_ms"),
        ]
        for old, new, signal, app in cases:
            with self.subTest(signal=signal):
                s = Session(self.path)
                self.session = s
                report = self.preview(self.variant(old, new))
                self.assertTrue(report["requiresMappingReview"], report)
                self.assert_affected(report, signal, app)
                self.assert_affected(report, signal, "actuator_cmd")
                before = self.snapshot()
                if not report["errors"]:
                    self.assertFalse(self.accept(report))
                    self.assertEqual(before, self.snapshot())
                    self.assertTrue(self.accept(report, reviewed=True), s.status_text)
                else:
                    self.assertFalse(self.accept(report, reviewed=True))
                    self.assertEqual(before, self.snapshot())

    def test_semantic_fields_are_not_treated_as_wire_changes(self):
        source = ' SG_ BlinkPeriodMs : 16|16@1+ (1,0) [100|10000] "ms"  EVB'
        for suffix in ('16|16@1+ (2,0) [100|10000] "ms"  EVB',
                       '16|16@1+ (1,4) [100|10000] "ms"  EVB',
                       '16|16@1+ (1,0) [100|9000] "ms"  EVB',
                       '16|16@1- (1,0) [100|10000] "ms"  EVB'):
            with self.subTest(suffix=suffix):
                report = self.preview(self.variant(source, ' SG_ BlinkPeriodMs : ' + suffix))
                self.assertTrue(report["requiresMappingReview"], report)
                self.assert_affected(report, "BlinkPeriodMs", "actuator_cmd")
                before = self.snapshot()
                self.assertFalse(self.accept(report))
                self.assertEqual(before, self.snapshot())

    def test_raw_group_member_change_and_timing_are_visible(self):
        report = self.preview(self.variant('StateChecksum : 56|8@1+ (1,0) [0|255]',
                                           'StateChecksum : 56|8@1+ (1,0) [0|127]'))
        self.assertTrue(report["requiresMappingReview"], report)
        self.assert_affected(report, "StateChecksum", "actuator_state")
        report = self.preview(self.variant('BA_ "GenMsgCycleTime" BO_ 384 20;',
                                           'BA_ "GenMsgCycleTime" BO_ 384 0;'))
        self.assertTrue(report["errors"], report)
        before = self.snapshot()
        self.assertFalse(self.accept(report, reviewed=True))
        self.assertEqual(before, self.snapshot())

    def test_invalid_candidate_never_mutates_dirty_group_draft(self):
        s = self.session
        data = s.group_data()
        s.edit_group("actuator_cmd", "load_commands", data["groups"]["actuator_cmd"],
                     data["raw"].get("actuator_cmd", []))
        self.assertIsNotNone(s.rte_draft)
        self.assertTrue(s.dirty)
        # Rename every occurrence; parser can still read it but mapping must reject it.
        self.new_path.write_text(self.old.replace("Load0Request", "RenamedRequest"),
                                 encoding="utf-8")
        report = self.preview(self.new_path)
        self.assertTrue(report["errors"], report)
        self.assert_affected(report, "Load0Request", "load_commands")
        before = self.snapshot()
        self.assertFalse(self.accept(report, reviewed=True))
        self.assertEqual(before, self.snapshot())

    def test_reserved_id_and_wrong_direction_are_rejected(self):
        report = self.preview(self.variant(frame_id=2016))
        self.assertTrue(report["errors"], report)
        before = self.snapshot()
        self.assertFalse(self.accept(report, reviewed=True))
        self.assertEqual(before, self.snapshot())
        report = self.preview(self.variant("BO_ 256 EvbActuatorCmd: 8 Tester",
                                           "BO_ 256 EvbActuatorCmd: 8 EVB"))
        self.assertTrue(report["errors"], report)
        before = self.snapshot()
        self.assertFalse(self.accept(report, reviewed=True))
        self.assertEqual(before, self.snapshot())

    def test_stale_report_cannot_apply_after_file_or_draft_edit(self):
        s = self.session
        report = self.preview(self.variant())
        self.assertFalse(report["errors"], report)
        self.variant(frame_id=261)
        before = self.snapshot()
        self.assertFalse(self.accept(report, reviewed=True))
        self.assertEqual(before, self.snapshot())

        report = self.preview(self.new_path)
        data = s.group_data()
        s.edit_group("actuator_cmd", "load_commands", data["groups"]["actuator_cmd"],
                     data["raw"].get("actuator_cmd", []))
        before = self.snapshot()
        self.assertFalse(self.accept(report, reviewed=True))
        self.assertEqual(before, self.snapshot())

    def test_event_group_cannot_become_periodic(self):
        body = CONFIG.parents[3] / "project/evb_body_demo/config"
        target = self.folder.parent / "body"
        shutil.copytree(body, target)
        self.folder = target
        self.path = target / "evb_body_demo.json"
        self.session = Session(self.path)
        self.new_path = target / "replacement.dbc"
        self.old_path = target / "can0.dbc"
        self.old = self.old_path.read_text(encoding="utf-8-sig")
        report = self.preview(self.variant('BA_ "GenMsgCycleTime" BO_ 385 0;',
                                           'BA_ "GenMsgCycleTime" BO_ 385 60;'))
        self.assertTrue(report["errors"], report)
        before = self.snapshot()
        self.assertFalse(self.accept(report, reviewed=True))
        self.assertEqual(before, self.snapshot())

    def test_accepted_matrix_must_not_change_before_save_or_generation(self):
        s = self.session
        report = self.preview(self.variant(frame_id=261))
        self.assertTrue(self.accept(report), s.status_text)
        approved_bytes = self.new_path.read_bytes()
        destination = self.folder / "save-as.json"
        output = (self.folder / s.doc["output"]).resolve()
        self.assertFalse(output.exists())
        self.variant(frame_id=262)
        before = self.snapshot()
        self.assertFalse(s.save_current())
        self.assertFalse(s.save_as_path(destination))
        self.assertIsNone(s.preview())
        self.assertFalse(s.build())
        self.assertFalse(destination.exists())
        self.assertFalse(output.exists())
        self.assertEqual(before, self.snapshot())

        # Restore the reviewed contents; unrelated configuration remains editable.
        self.new_path.write_bytes(approved_bytes)
        s.set_message(0, "EvbActuatorCmd", "timeout_ms", 333)
        self.assertTrue(s.save_current(), s.status_text)
        reopened = Session(self.path)
        self.assertEqual(reopened.doc["buses"][0]["messages"]["EvbActuatorCmd"]["timeout_ms"],
                         333)
        self.assertEqual((self.folder / reopened.doc["buses"][0]["dbc"]).resolve(),
                         self.new_path.resolve())

    def test_reviewed_path_survives_channel_changes_and_shared_references(self):
        s = self.session
        s.doc.pop("hardware_profile", None)
        s.doc.pop("app_bindings", None)
        for bus in s.doc["buses"]:
            bus.pop("controller", None)
        report = self.preview(self.variant())
        self.assertTrue(self.accept(report))
        s.set_bus_field(0, "channel", 2)
        self.new_path.write_text(self.old + "\n", encoding="utf-8")
        self.assertFalse(s.save_current())
        s.doc["buses"][1]["dbc"] = s.doc["buses"][0]["dbc"]
        s.remove_bus(0)
        self.assertFalse(s.save_current())
        s.remove_bus(0)
        self.assertTrue(s.save_current())

    def test_same_path_discloses_missing_previous_contents(self):
        report = self.preview(self.old_path)
        self.assertTrue(report["samePath"], report)
        self.assertEqual(report["changes"], [])

    def test_cli_reports_candidate_without_editing_project(self):
        path = self.variant(frame_id=261)
        before = self.snapshot()
        args = [sys.executable, "-B", str(Path(__file__).resolve().parents[1]),
                "compare-dbc", str(self.path), "--channel", "0", "--dbc", str(path)]
        run = subprocess.run(args, capture_output=True, encoding="utf-8",
                             env=dict(os.environ, PYTHONIOENCODING="utf-8"), check=False)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertFalse(json.loads(run.stdout)["errors"])
        self.assertEqual(before, self.snapshot())
        self.variant(frame_id=2016)
        before = self.snapshot()
        run = subprocess.run(args, capture_output=True, encoding="utf-8",
                             env=dict(os.environ, PYTHONIOENCODING="utf-8"), check=False)
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertTrue(json.loads(run.stdout)["errors"])
        self.assertEqual(before, self.snapshot())


if __name__ == "__main__":
    unittest.main()
