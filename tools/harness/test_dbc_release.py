"""Release evidence is checked by content and refuses unfinished batches."""
import json
from pathlib import Path
import tempfile
import unittest
import xml.etree.ElementTree as ET

from dbc_release import (dependencies, idle, sha, verify_artifacts, verify_body_schedule,
                         verify_evb_options, verify_project_options)


class ReleaseEvidenceTest(unittest.TestCase):
    def test_incomplete_batch_blocks_readers_without_removing_marker(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            idle(root)
            marker = root / ".can-dbc-transaction"
            marker.mkdir()
            with self.assertRaisesRegex(ValueError, "Incomplete DBC batch"):
                idle(root)
            self.assertTrue(marker.is_dir())

    def test_artifact_bytes_and_names_are_bound(self):
        with tempfile.TemporaryDirectory() as tmp:
            obj = Path(tmp).resolve()
            records = {}
            for suffix in (".hex", ".axf", ".map"):
                path = obj / ("demo" + suffix)
                path.write_bytes(suffix.encode("ascii"))
                records[suffix] = {"file": path.name, "sha256": sha(path)}
            verify_artifacts(obj, "demo", records)
            with self.assertRaisesRegex(ValueError, "Missing or extra"):
                verify_artifacts(obj, "demo", {".hex": records[".hex"]})
            (obj / "demo.hex").write_bytes(b"modified after the build")
            with self.assertRaisesRegex(ValueError, "Keil artifact differs"):
                verify_artifacts(obj, "demo", records)
            records[".hex"]["file"] = "../demo.hex"
            with self.assertRaisesRegex(ValueError, "Path leaves workspace"):
                verify_artifacts(obj, "demo", records)

    def test_actual_dependency_coverage_is_required(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp).resolve()
            project = work / "project/demo.uvprojx"
            obj = project.parent / "obj"
            obj.mkdir(parents=True)
            listing = obj / "demo.d"
            listing.write_text("./obj/demo.o: ..\\src\\demo.c \\\n  ..\\src\\demo.h\n",
                               encoding="ascii")
            self.assertEqual(dependencies(work, project, obj, ["src/demo.c"]),
                             {work / "src/demo.c", work / "src/demo.h"})
            with self.assertRaisesRegex(ValueError, "dependency coverage"):
                dependencies(work, project, obj, ["src/other.c"])
            listing.write_text("./obj/demo.o: ..\\src\\demo.c ..\\..\\external.h\n",
                               encoding="ascii")
            with self.assertRaisesRegex(ValueError, "Path leaves workspace"):
                dependencies(work, project, obj, ["src/demo.c"])

    def test_optimization_change_invalidates_the_keil_project(self):
        template = ("<Project><Target><TargetName>{}</TargetName><TargetOption>"
                    "<TargetArmAds><Cads><uC99>{}</uC99><Optim>{}</Optim></Cads></TargetArmAds>"
                    "</TargetOption><Groups>{}</Groups></Target></Project>")
        source = ET.fromstring(template.format("template", 0, 1, "unused"))
        compiled = ET.fromstring(template.format("board", 1, 1, "selected"))
        verify_project_options(compiled, source, from_template=True)
        injected = ET.SubElement(compiled.find(".//Groups"), "FileOption")
        with self.assertRaisesRegex(ValueError, "group or file options"):
            verify_project_options(compiled, source, from_template=True)
        compiled.find(".//Groups").remove(injected)
        source.find(".//Optim").text = "4"
        with self.assertRaisesRegex(ValueError, "project options differ"):
            verify_project_options(compiled, source, from_template=True)
        with self.assertRaisesRegex(ValueError, "project options differ"):
            verify_project_options(compiled, source, from_template=False)

    def test_body_schedule_requires_both_scenarios_and_abis(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "result.json"
            cases = {"tx_schedule": {"rc": 0}, "tx_schedule_mode": {"rc": 0}}
            result = {"scenarios": list(cases), "all_case_traces_identical": True,
                      "abi": {"native": {"cases": dict(cases)}, "short-enum": {"cases": dict(cases)}}}
            path.write_text(json.dumps(result), encoding="utf-8")
            verify_body_schedule(path)
            del result["abi"]["short-enum"]["cases"]["tx_schedule_mode"]
            path.write_text(json.dumps(result), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "tx_schedule_mode"):
                verify_body_schedule(path)

    def test_evb_generated_options_match_make_log(self):
        fields = {"VariousControls/Define": "A=1", "VariousControls/IncludePath": "../inc",
                  "LDads/Misc": "stack", "Target/TargetName": "EVB",
                  "TargetCommonOption/OutputName": "demo",
                  "TargetCommonOption/OutputDirectory": "./obj",
                  "TargetArmAds/Cads/uC99": "1", "TargetArmAds/Cads/uGnu": "1"}
        tree = ET.Element("Project")
        for field, value in fields.items():
            parent, _, child = field.rpartition("/")
            node = tree
            for part in parent.split("/"):
                folder = node.find(part)
                node = folder if folder is not None else ET.SubElement(node, part)
            ET.SubElement(node, child).text = value
        log = "\n".join(f"uv5_set: '//{field} = {value}'" for field, value in fields.items())
        verify_evb_options(tree, log)
        tree.find(".//IncludePath").text = "../different;../inc"
        with self.assertRaisesRegex(ValueError, "option differs from make prj"):
            verify_evb_options(tree, log)
