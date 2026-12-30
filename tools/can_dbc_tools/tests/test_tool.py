from pathlib import Path
import copy
import json
import shutil
import subprocess
import tempfile
import unittest

from can_dbc.project import load, plan, save
from can_dbc.generator import checked_manifest, generate, render

ROOT = Path(__file__).resolve().parents[1]
DBC = ROOT.parents[1] / "src/mid/dbc"
EVB = ROOT.parents[1] / "src/tasks/cvm0146_evb"
CONFIG = EVB / "config"


class TestTool(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.doc = load(ROOT / "cvm0146.json")
        self.doc["output"] = "out"
        for b in self.doc["buses"]:
            b["dbc"] = str(DBC / "dbc_example.dbc")

    def test_evb_config_can_move_with_product(self):
        config = self.base / "another_product/config"
        shutil.copytree(CONFIG, config)
        project = plan(load(config / "cvm0146_evb.json"), config)
        self.assertEqual(project.output, config.parent / "generated")
        generate(project)
        reference = EVB / "generated"
        for path in project.output.rglob("*"):
            if path.is_file():
                relative = path.relative_to(project.output)
                self.assertEqual(path.read_bytes(), (reference / relative).read_bytes(), relative)

    def test_standard_profile_has_no_product_hardware_files(self):
        self.doc["hardware_profile"] = "standard"
        self.doc["rx_budget"] = 8
        self.doc["buses"][0]["controller"] = {"baud": 500000, "sample_point": 8000,
                                              "tx_mailboxes": 16, "irq_priority": 3}
        p = plan(self.doc, self.base)
        files = render(p)
        self.assertNotIn("Makefile", files)
        self.assertNotIn("can_cfg.c", files)
        self.assertNotIn("canif_cfg.c", files)
        self.assertIn("dbc_generated_can0.c", files)
        manifest = json.loads(files["manifest.json"])
        self.assertEqual(manifest["sources"], sorted(name for name in files if name.endswith(".c")))
        self.assertEqual(set(manifest["files"]), set(files) - {"manifest.json"})

    def test_standard_manifest_staleness_and_ownership(self):
        config = self.base / "config"
        shutil.copytree(CONFIG, config)
        doc = load(config / "cvm0146_evb.json")
        doc.update(hardware_profile="standard", output="../out")
        p = plan(doc, config)
        generate(p)
        published = checked_manifest(p)
        self.assertIn("rte", published["include_dirs"])
        self.assertIn("rte/app_signals.c", published["sources"])
        mapping = config / doc["app_bindings"]
        model = config / json.loads(mapping.read_text(encoding="utf-8"))["model"]
        for source in (config / doc["buses"][0]["dbc"], mapping, model):
            with self.subTest(source=source.name):
                original = source.read_bytes()
                source.write_bytes(original + b"\n")
                fresh = plan(doc, config)
                self.assertNotEqual(fresh.input_digest, p.input_digest)
                with self.assertRaisesRegex(ValueError, "missing or stale"):
                    checked_manifest(fresh)
                source.write_bytes(original)
                self.assertEqual(checked_manifest(plan(doc, config)), published)
        self.assertEqual(checked_manifest(plan(doc, config)), published)
        artifact = p.output / published["sources"][0]
        artifact.write_bytes(artifact.read_bytes() + b"\r\n")
        with self.assertRaisesRegex(ValueError, "missing or stale"):
            checked_manifest(plan(doc, config))
        generate(plan(doc, config))
        extra = p.output / "my_probe.c"
        extra.write_text("handwritten", encoding="utf-8")
        self.assertNotIn(extra.name, checked_manifest(plan(doc, config))["sources"])
        header = p.output / "dbc_comm.h"
        header.write_text("handwritten", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Unlisted header"):
            checked_manifest(plan(doc, config))
        self.assertEqual(header.read_text("utf-8"), "handwritten")
        header.unlink()
        nested = p.output / "ulp/config.h"
        nested.parent.mkdir()
        nested.write_text("handwritten", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Unlisted header"):
            checked_manifest(plan(doc, config))
        self.assertEqual(nested.read_text("utf-8"), "handwritten")
        nested.unlink()
        tx = p.output / ".can-dbc-transaction"
        tx.mkdir()
        with self.assertRaisesRegex(ValueError, "batch active"):
            checked_manifest(plan(doc, config))

    def test_standard_manifest_rollback(self):
        from unittest.mock import patch
        from can_dbc import batch

        self.doc["hardware_profile"] = "standard"
        p = plan(self.doc, self.base)
        generate(p)
        original = {path.relative_to(p.output): path.read_bytes()
                    for path in p.output.rglob("*") if path.is_file()}
        self.doc["buses"][0]["messages"] = {"BenchReply": {"period_ms": 10}}
        fresh = plan(self.doc, self.base)
        publish = batch._publish
        def fail_manifest(target, staged, entry):
            publish(target, staged, entry)
            if entry["name"] == "manifest.json":
                raise OSError("manifest publish failure")
        with patch.object(batch, "_publish", side_effect=fail_manifest):
            with self.assertRaisesRegex(OSError, "manifest publish failure"):
                generate(fresh)
        self.assertEqual(original, {path.relative_to(p.output): path.read_bytes()
                                    for path in p.output.rglob("*") if path.is_file()})
        self.assertEqual(checked_manifest(p)["input_digest"], p.input_digest)

    def test_stability_and_guard(self):
        p = plan(self.doc, self.base)
        self.assertEqual(len(generate(p, check=True)), 11)
        self.assertFalse(p.output.exists())
        generate(p)
        self.assertFalse(generate(p))
        legacy = p.output / "dbc_generated.h"
        legacy.write_text("/* Generated by can_dbc_tools */\n")
        self.assertEqual(generate(p, check=True), ["dbc_generated.h"])
        self.assertTrue(legacy.exists())
        self.assertEqual(generate(p), ["dbc_generated.h"])
        self.assertFalse(legacy.exists())
        path = p.output / "Makefile"
        path.write_text("handwritten")
        with self.assertRaises(ValueError):
            generate(p)
        self.assertEqual(path.read_text(), "handwritten")

    def test_distinct_dbc_and_node(self):
        other = self.base / "another.dbc"
        shutil.copy(DBC / "dbc_example.dbc", other)
        self.doc["buses"][1].update(dbc=other.name, node="Tester")
        p = plan(self.doc, self.base)
        self.assertEqual([f.direction for f in p.frames], ["rx", "tx", "tx", "rx"])
        files = render(p)
        self.assertIn("dbc_generated_can1.c", files)
        self.assertIn("dbc_binding_can1.c", files)
        self.assertNotIn("dbc_generated.c", files)
        self.assertIn("dbc_generated_can1_bench_reply_unpack", files["dbc_binding_can1.c"])
        self.assertIn('"dbc_binding_can1.h"', files["dbc_bindings.h"])
        self.assertIn("dbc_can1_bind_receive(msg)", files["dbc_bindings.c"])

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_index_tables_with_sparse_one_way_channels(self):
        self.doc["buses"][0]["messages"] = {"BenchReply": {"direction": "off"}}
        self.doc["buses"][1].update(channel=2, messages={
            "BenchRequest": {"direction": "off"},
            "BenchReply": {"period_ms": 10},
        })
        p = plan(self.doc, self.base)
        generate(p)
        harness = self.base / "one_way.c"
        harness.write_text(r'''
#include "dbc_bindings.h"
#include <assert.h>

static unsigned sent;

static DbcComm_TxResult submit(DbcComm_CanNodeType node, const DbcComm_CanMsgType *msg,
                               bool latest_only)
{
    assert(node == DBCCOMM_NODE_2 && msg->id == 0x180 && latest_only);
    ++sent;
    return DBC_TX_ACCEPTED;
}

int main(void)
{
    assert(dbc_bind_init(submit, 0));
    assert(!dbc_can0.tx.messageCount && !dbc_can0.tx.config && !dbc_can0.tx.messages);
    assert(!dbc_can2.rx.messageCount && !dbc_can2.rx.config && !dbc_can2.rx.messages);
    assert(dbc_can0.rx.messageCount == 1 && dbc_can0.rx.config[0].id == 0x100);
    assert(dbc_can2.tx.messageCount == 1 && dbc_can2.tx.config[0].id == 0x180);

    dbc_bind_enable_rx(DBCCOMM_NODE_0, true);
    dbc_bind_enable_tx(DBCCOMM_NODE_2, true);
    dbc_bind_enable_tx(DBCCOMM_NODE_1, true);
    assert(!dbc_bind_tx_enabled(DBCCOMM_NODE_1));

    const DbcComm_CanMsgType msg = {.id=0x100, .dlc=8};
    assert(!dbc_bind_receive_aged(DBCCOMM_NODE_1, &msg, 0));
    assert(dbc_bind_receive_aged(DBCCOMM_NODE_0, &msg, 0));
    assert(dbc_can0.rx.messages[0].hasValid);
    assert(!DbcComm_SendByIndex(&dbc_can2, 1));
    dbc_bind_tx_elapsed(1);
    assert(sent == 1);
    return 0;
}
''')
        exe = self.base / "one_way.exe"
        subprocess.run(["gcc", "-std=c99", "-pedantic-errors",
                        "-I", DBC.parents[1] / "include", "-I", DBC, "-I", p.output, harness,
                        DBC / "dbc_comm.c", DBC / "dbc_rx.c", DBC / "dbc_tx.c",
                        *p.output.glob("*.c"), "-o", exe], check=True)
        subprocess.run([exe], check=True, timeout=5)

    def test_invalid_project(self):
        for change in (dict(channel=1), dict(reserved_ids=[256]), dict(node="missing"),
                       dict(messages={"BenchRequest": {"timeout_ms": -1}}),
                       dict(messages={"BenchRequest": {"timeout_ms": 0.5}}),
                       dict(messages={"BenchReply": {"period_ms": 65536}}),
                       dict(messages={"Missing": {"direction": "rx"}})):
            doc = dict(self.doc, buses=[dict(self.doc["buses"][0], **change), self.doc["buses"][1]])
            with self.subTest(change=change), self.assertRaises(ValueError):
                plan(doc, self.base)

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_runtime(self):
        self.doc["buses"][0]["messages"] = {
            "BenchReply": {"period_ms": 10}, "BenchRequest": {"timeout_ms": 20}}
        p = plan(self.doc, self.base)
        generate(p)
        harness = self.base / "main.c"
        harness.write_text('''
#include "dbc_bindings.h"
#include <assert.h>
static int sent;
static DbcComm_TxResult send(DbcComm_CanNodeType n, const DbcComm_CanMsgType *m, bool latest_only)
{
    assert(latest_only && n == 0 && m->id == 0x180 && m->dlc == 8);
    sent++;
    return DBC_TX_ACCEPTED;
}
int main(void)
{
    DbcComm_CanNodeType failed;
    assert(!dbc_bind_init(0, &failed));
    assert(failed == DBCCOMM_NODE_0);
    assert(dbc_bind_init(send, &failed));
    dbc_bind_enable_rx(DBCCOMM_NODE_0, true);
    dbc_bind_enable_tx(DBCCOMM_NODE_1, true);

    /* Fail the second channel after a successful startup. */
    dbc_can1.node = DBCCOMM_NODE_NUM;
    assert(!dbc_bind_init(send, &failed));
    assert(failed == DBCCOMM_NODE_1);
    assert(!dbc_can0.initialized && !dbc_can1.initialized);
    dbc_bind_enable_tx(DBCCOMM_NODE_0, true);
    dbc_bind_enable_rx(DBCCOMM_NODE_1, true);
    assert(!dbc_can0.tx.enabled && !dbc_can1.rx.enabled);
    assert(!dbc_can0.rx.enabled && !dbc_can1.tx.enabled);
    dbc_bind_run();
    assert(sent == 0);

    dbc_can1.node = DBCCOMM_NODE_1;
    assert(dbc_bind_init(send, &failed));
    assert(dbc_can0.initialized && dbc_can1.initialized);
    assert(!dbc_can0.rx.enabled && !dbc_can1.tx.enabled);
    dbc_bind_enable_rx(DBCCOMM_NODE_0, true);
    dbc_bind_enable_tx(DBCCOMM_NODE_0, true);
    dbc_bind_enable_tx(DBCCOMM_NODE_1, true);
    DbcComm_CanMsgType m = {.id=0x100, .dlc=8, .data={99,0,205,255,29,0,18,52}};
    dbc_bind_receive(0, &m);
    assert(can0_bench_request_valid_count == 1 && can1_bench_request_valid_count == 0);
    assert(can0_bench_request.temperature == -51 && can0_bench_request.tag == 0x1234);
    for(int i=0;i<19;i++) dbc_bind_run();
    assert(sent == 2 && !can0_bench_request_timeout());
    m.dlc = 7;
    dbc_bind_receive(0, &m);
    dbc_bind_run();
    assert(can0_bench_request_timeout() && can0_bench_request_invalid_count == 1);
    dbc_bind_enable_tx(DBCCOMM_NODE_0, false);
    for(int i=0;i<20;i++) dbc_bind_run();
    assert(sent == 2);
    dbc_bind_enable_tx(DBCCOMM_NODE_0, true);
    dbc_bind_tx_elapsed(35);
    assert(sent == 3);
    dbc_bind_tx_elapsed(5);
    assert(sent == 3);
    dbc_bind_tx_elapsed(1);
    assert(sent == 4);
    return 0;
}
''')
        exe = self.base / "test.exe"
        subprocess.run(["gcc", "-std=c99", "-I", DBC.parents[1] / "include", "-I", DBC, "-I", p.output, harness,
                        DBC / "dbc_comm.c", DBC / "dbc_rx.c", DBC / "dbc_tx.c", *p.output.glob("*.c"), "-o", exe], check=True)
        subprocess.run([exe], check=True, timeout=5)

    def test_board_save_as_preserves_paths(self):
        from can_dbc.session import Session
        session = Session(CONFIG / "cvm0146_evb.json")
        dest = self.base / "copy.json"
        self.assertTrue(session.save_as_path(dest))
        reopened = Session(dest)
        self.assertEqual((dest.parent / reopened.doc["app_bindings"]).resolve(),
                         self.base / "copy_bindings.json")
        self.assertIsNotNone(reopened.validate(), reopened.status_text)
        self.assertEqual(len(reopened.preview()), 24)

    def test_session_editing(self):
        from can_dbc.session import Session
        path = self.base / "project.json"
        save(path, self.doc)
        s = Session(path)
        snap = s.snapshot()
        self.assertEqual(snap["selectedBus"], 0)
        self.assertEqual([f["name"] for f in snap["current"]["frames"]], ["BenchRequest", "BenchReply"])
        self.assertEqual(snap["current"]["counts"], {"rx": 1, "tx": 1, "off": 0})
        self.assertEqual(snap["current"]["frames"][1]["direction"], "tx")
        s.select_bus(1)
        s.set_message(1, "BenchReply", "period_ms", 100)
        self.assertTrue(s.dirty)
        snap = s.snapshot()
        self.assertEqual(snap["current"]["frames"][1]["period"], 100)
        self.assertEqual(snap["current"]["frames"][0]["period"], 0)
        files = s.preview()
        self.assertEqual(len(files), 11)
        self.assertIn("dbc_generated_can1.h", files)
        self.assertIn("dbc_binding_can1.c", files)
        self.assertIn(".period_ms = 100u,", files["dbc_binding_can1.c"])
        self.assertIn(".tryPack = dbc_can1_pack_bench_reply,", files["dbc_binding_can1.c"])
        self.assertTrue(s.build())
        self.assertFalse(s.dirty)
        self.assertEqual(load(path)["buses"][1]["messages"]["BenchReply"]["period_ms"], 100)
        self.assertIn(".period_ms = 100u,", (self.base / "out" / "dbc_binding_can1.c").read_text(encoding="utf-8"))

    def test_session_rejects_bad_edits(self):
        from can_dbc.gui import WebApi
        from can_dbc.session import Session
        path = self.base / "project.json"
        save(path, self.doc)
        api = WebApi(Session(path))
        res = api.set_message(0, "BenchRequest", "timeout_ms", -1)
        self.assertTrue(res["state"]["status"]["error"])
        self.assertEqual(res["state"]["current"]["frames"][0]["timeout"], 1000)
        res = api.set_message(0, "Missing", "direction", "rx")
        self.assertTrue(res["state"]["status"]["error"])
        res = api.set_bus_field(0, "channel", 9)
        self.assertTrue(res["state"]["status"]["error"])
        res = api.set_reserved(0, "nope")
        self.assertTrue(res["state"]["status"]["error"])
        self.assertEqual(res["state"]["buses"][0]["reservedText"], "0x7df, 0x7e0, 0x7e8")
        self.assertEqual(res["state"]["status"]["text"], "保留 ID 需要逗号分隔的标准帧 ID，已恢复原值")
        res = api.set_message(0, "BenchRequest", "direction", "off")
        self.assertEqual(res["state"]["current"]["counts"], {"rx": 0, "tx": 1, "off": 1})
        self.assertEqual(res["state"]["current"]["frames"][0]["direction"], "off")
        res = api.build()
        self.assertTrue(res.get("showPreview"))
        self.assertFalse(res["state"]["status"]["error"])

    def _board_project(self):
        doc = load(CONFIG / "cvm0146_evb.json")
        doc["output"] = "out_board"
        for bus in doc["buses"]:
            bus["dbc"] = str((CONFIG / bus["dbc"]).resolve())
        doc["app_bindings"] = str((CONFIG / doc["app_bindings"]).resolve())
        return doc

    def test_signal_groups_save_as(self):
        from can_dbc import editor
        doc = self._board_project()
        project = plan(doc, self.base)
        dest = self.base / "copy.json"
        editor.persist(dest, doc, project.app_bindings, separate=True)
        copy = plan(load(dest), dest.parent)
        self.assertEqual(copy.app_bindings["_groups"], project.app_bindings["_groups"])
        self.assertEqual(copy.app_bindings["tx_group_raw"], project.app_bindings["tx_group_raw"])
        header = render(copy)["rte/app_signals.h"]
        self.assertIn("app_signal_read_actuator_cmd(", header)
        self.assertIn("app_signal_write_actuator_state(", header)
        self.assertNotIn("app_signal_write_load0_state(", header)

    def test_rx_group_sources_and_names(self):
        project = plan(self._board_project(), self.base)
        binding = project.app_bindings
        groups = binding.pop("_groups")
        binding.pop("tx_group_raw")
        self.assertNotIn("read_actuator_cmd", render(project)["rte/app_signals.h"])
        spec = groups["actuator_cmd"]
        invalid = [None, {"cmd": dict(spec, direction="out")},
                   {"signal_status": spec}, {"load0_request": spec}, {"bad-name": spec}]
        for fields in ([], ["unknown"], ["load0_state"], ["load0_request"] * 2,
                       ["load0_request", "tester_authority"], ["cmd_counter", "rgb_request_mode"]):
            invalid.append({"cmd": dict(spec, members=fields)})
        for entry in invalid:
            binding["_groups"] = entry
            with self.subTest(groups=entry), self.assertRaises(ValueError):
                render(project)

    def test_tx_raw_binding_requires_model(self):
        from can_dbc.mapping import load_bindings

        raw = {"version": 1, "signals": [], "tx_group_raw": {"actuator_state": ["StateChecksum"]}}
        path = self.base / "no_model.json"
        path.write_text(json.dumps(raw), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "requires a signal model"):
            load_bindings(path)
        project = plan(self._board_project(), self.base)
        del project.app_bindings["_model"]
        with self.assertRaisesRegex(ValueError, "requires a signal model"):
            render(project)

    def test_button_event_contract(self):
        path = ROOT.parents[1] / "project/evb_body_demo/config/evb_body_demo.json"
        project = plan(load(path), path.parent)
        binding = project.app_bindings
        groups = binding["_groups"]
        spec = groups["button_event"]
        files = render(project)
        header = files["rte/app_signals.h"]
        self.assertIn("app_signal_request_button_event(", header)
        self.assertNotIn("can0_button_event_send(", files["dbc_binding_can0.h"])
        for member in spec["members"]:
            self.assertNotIn(f"app_signal_write_{member}(", header)
            self.assertIn(f"app_signal_read_{member}(", header)
        for change in (dict(producer=""), dict(on_reject="keep_last"),
                       dict(members=spec["members"][:-1]), dict(members=spec["members"] * 2)):
            groups["button_event"] = dict(spec, **change)
            with self.subTest(change=change), self.assertRaises(ValueError):
                render(project)
        groups["button_event"] = spec
        binding["tx_group_raw"] = {"button_event": []}
        with self.assertRaisesRegex(ValueError, "no raw fallback"):
            render(project)

    def test_tx_group_contract(self):
        project = plan(self._board_project(), self.base)
        bindings = project.app_bindings
        groups = bindings["_groups"]
        spec = groups["actuator_state"]
        header = render(project)["rte/app_signals.h"]
        for member in spec["members"]:
            self.assertNotIn(f"app_signal_write_{member}(", header)
            self.assertIn(f"app_signal_read_{member}(", header)
        self.assertIn("app_signal_write_analog_valid(", header)
        for fields in ([], spec["members"][:-1], spec["members"] + ["state_counter"],
                       spec["members"] + ["battery_voltage"], ["load0_request"]):
            groups["actuator_state"] = dict(spec, members=fields)
            with self.subTest(fields=fields), self.assertRaises(ValueError):
                render(project)
        groups["actuator_state"] = spec
        for changes in ({"direction": "in"}, {"producer": ""}, {"on_reject": "clear"}, {"on_reject": "drop"}):
            groups["actuator_state"] = dict(spec, **changes)
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                render(project)
        groups["actuator_state"] = spec
        for raw in ([], ["StateChecksum", "StateChecksum"], ["Load0State"]):
            bindings["tx_group_raw"] = {"actuator_state": raw}
            with self.subTest(raw=raw), self.assertRaises(ValueError):
                render(project)
        bindings["tx_group_raw"] = {n: ["StateChecksum"] for n in ("actuator_state", "another")}
        groups["another"] = spec
        with self.assertRaisesRegex(ValueError, "overlapping"):
            render(project)
        del groups["another"]
        with self.assertRaisesRegex(ValueError, "unknown TX group"):
            render(project)

    def test_board_generates_comm_and_app_signals(self):
        doc = self._board_project()
        p = plan(doc, self.base)
        files = render(p)
        self.assertEqual(len(files), 24)
        for name in ("can_cfg.h", "can_cfg.c", "canif_tables.h", "canif_tables.c"):
            self.assertIn(name, files)
        self.assertIn("comm_signals.h", files)
        self.assertIn("rte/app_signals.h", files)
        self.assertIn("comm_signals.o rte_comm.o rte/", files["Makefile"])
        self.assertIn("inc-y += rte/", files["Makefile"].splitlines())
        self.assertIn("obj-y += app_signals.o", files["rte/Makefile"])
        self.assertIn("COMM_SIG_CAN0_EVB_ACTUATOR_CMD_LOAD0_REQUEST", files["comm_signals.h"])
        self.assertIn("app_signal_read_load0_request(app_load0_request_t *value", files["rte/app_signals.h"])
        self.assertIn("RTE_LOAD_REQUEST_BLINK = 2", files["rte/rte_types.h"])
        self.assertIn("#define APP_LOAD0_REQUEST_BLINK RTE_LOAD_REQUEST_BLINK", files["rte/rte_types.h"])
        self.assertIn("typedef rte_load_request_t app_load2_request_t;", files["rte/rte_types.h"])
        self.assertEqual(files["rte/rte_internal.h"].count("app_signal_status_t rx_can0_evb_actuator_cmd;"), 1)
        self.assertNotIn("status[APP_SIGNAL_COUNT]", files["rte/rte_internal.h"])
        self.assertIn("bool status_battery_voltage;", files["rte/rte_internal.h"])
        for channel in range(3):
            self.assertNotIn(f"load{channel}_enable", files["rte/rte_internal.h"])
        self.assertNotIn("app_signal_write_load0_state(", files["rte/app_signals.h"])
        self.assertIn("app_signal_write_accel_x_mg(int32_t value)", files["rte/app_signals.h"])
        self.assertIn("app_signal_write_battery_voltage(float value)", files["rte/app_signals.h"])
        self.assertIn("app_signal_write_uptime_ms(uint32_t value)", files["rte/app_signals.h"])
        self.assertIn("app_signal_read_host_time_ms(uint32_t *value", files["rte/app_signals.h"])
        self.assertIn("app_signal_read_rgb_request_red_pct(float *value", files["rte/app_signals.h"])
        generate(p)
        self.assertFalse(generate(p))
        # Removing RTE also detaches the snapshot builders from both bindings.
        bare = dict(doc)
        bare.pop("app_bindings")
        stale = generate(plan(bare, self.base))
        self.assertEqual(set(stale), {
            "comm_signals.h", "comm_signals.c", "rte/app_signals.h", "rte/app_signals.c",
            "rte/rte_types.h", "rte/rte_internal.h", "rte/Makefile",
            "rte_comm.h", "rte_comm.c", "Makefile",
            "dbc_binding_can0.c", "dbc_binding_can1.c",
        })
        self.assertFalse((p.output / "rte/app_signals.h").exists())
        self.assertTrue((p.output / "dbc_generated_can0.h").exists())

    def test_turn_lamp_raw_bindings_generate_the_checked_in_product(self):
        config = ROOT.parents[1] / "project/turn_lamp/config"
        # 保留配置文件中的相对路径，生成结果的来源注释才能逐字节比较。
        config_copy = self.base / "turn_cfg"
        shutil.copytree(config, config_copy)
        doc = load(config_copy / "turn_lamp.json")
        doc["output"] = "turn_lamp_out"
        p = plan(doc, config_copy)
        files = render(p)
        # 电压直接使用 RTE 中的 uint16 mV 原值，不经过浮点缩放或 encode。
        self.assertIn("uint16_t value = rte_store.left_voltage_mv_value;", files["rte_comm.c"])
        self.assertNotIn("left_voltage_encode(value)", files["rte_comm.c"])
        # 一位布尔量写 RTE 的 uint8 时仍要挡住 2 及以上，不能截成 0/1。
        self.assertIn("if (value >= 2ULL)", files["rte_comm.c"])
        generate(p)
        reference = ROOT.parents[1] / "project/turn_lamp/generated"
        for name, text in files.items():
            self.assertEqual((p.output / name).read_bytes(), (reference / name).read_bytes(), name)

        # raw 只允许用于方向为 out、类型与 DBC 原始存储一致的整数应用信号。
        mapping = json.loads((config_copy / "bindings.json").read_text(encoding="utf-8"))
        model = json.loads((config_copy / "signals.json").read_text(encoding="utf-8"))
        cases = []
        bad = copy.deepcopy(mapping)
        bad["signals"][7]["raw"] = False
        cases.append((bad, model))
        bad = copy.deepcopy(mapping)
        bad["signals"][0]["raw"] = True
        cases.append((bad, model))
        bad_model = copy.deepcopy(model)
        bad_model["signals"]["left_voltage_mv"].update(type="float", default=0)
        cases.append((mapping, bad_model))
        for index, (bad_binding, bad_model) in enumerate(cases):
            with self.subTest(index=index):
                (config_copy / "bad_signals.json").write_text(
                    json.dumps(bad_model), encoding="utf-8")
                bad_binding["model"] = "bad_signals.json"
                path = config_copy / "bad_bindings.json"
                path.write_text(json.dumps(bad_binding), encoding="utf-8")
                with self.assertRaises(ValueError):
                    render(plan(dict(doc, app_bindings="bad_bindings.json"), config_copy))

    def test_board_app_bindings_are_validated(self):
        doc = self._board_project()
        mapping = json.loads((CONFIG / "cvm0146_evb_bindings.json").read_text(encoding="utf-8"))
        mapping["model"] = str(CONFIG / mapping["model"])
        cases = []
        m = copy.deepcopy(mapping); m["signals"][0]["signal"] = "NoSuchSignal"; cases.append(m)
        m = copy.deepcopy(mapping); m["signals"][0]["direction"] = "out"; cases.append(m)
        m = copy.deepcopy(mapping); m["signals"][1]["name"] = m["signals"][0]["name"]; cases.append(m)
        m = copy.deepcopy(mapping); m["signals"][1] = dict(m["signals"][0]); cases.append(m)
        m = copy.deepcopy(mapping); m["signals"][0]["name"] = "Bad-Name"; cases.append(m)
        for index, bad in enumerate(cases):
            path = self.base / f"bad_bindings_{index}.json"
            path.write_text(json.dumps(bad), encoding="utf-8")
            test_doc = dict(doc, app_bindings=str(path))
            with self.subTest(index=index), self.assertRaises(ValueError):
                render(plan(test_doc, self.base))

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_board_generated_runtime(self):
        doc = self._board_project()
        p = plan(doc, self.base)
        generate(p)
        harness = self.base / "board_main.c"
        harness.write_text(r'''
#include "app_signals.h"
#include "rte_comm.h"
#include "evb_load_requests.h"
#include "dbc_bindings.h"
#include <assert.h>
#include <math.h>
#include <string.h>

static unsigned analog_sent;
static DbcComm_TxResult state_result = DBC_TX_ACCEPTED;
static unsigned state_attempts;
static uint8_t state_wire[8];
static DbcComm_TxResult tx_result = DBC_TX_ACCEPTED;
static unsigned periodic_attempts, explicit_attempts;
static DbcComm_TxResult send_shim(DbcComm_CanNodeType node, const DbcComm_CanMsgType *m,
                                bool latest_only)
{
    if (node == DBCCOMM_NODE_0 && m->id == 0x180) {
        assert(m->dlc == sizeof(state_wire));
        memcpy(state_wire, m->data, sizeof(state_wire));
        ++state_attempts;
        return state_result;
    }
    if (node == DBCCOMM_NODE_1 && m->id == 0x210) {
        if (latest_only)
            ++periodic_attempts;
        else
            ++explicit_attempts;
        if (tx_result != DBC_TX_ACCEPTED)
            return tx_result;
        ++analog_sent;
    }
    return DBC_TX_ACCEPTED;
}

static void receive0(const uint8_t *data, uint32_t id, uint8_t len, uint8_t extended,
                     uint32_t received_ms)
{
    DbcComm_CanMsgType m = {0};
    m.id = id; m.dlc = len; m.ide = extended;
    memcpy(m.data, data, len);
    dbc_bind_receive_timed(DBCCOMM_NODE_0, &m, 0, received_ms);
}

int main(void)
{
    bcm_lamp_t lamp = {0};
    app_signal_status_t st;
    app_load0_request_t req;
    app_outputs_enabled_t en;
    uint32_t u32;
    float f32;
    int i;

    assert(dbc_bind_init(send_shim, 0));
    dbc_bind_enable_rx(DBCCOMM_NODE_0, true);
    dbc_bind_enable_rx(DBCCOMM_NODE_1, true);
    dbc_bind_enable_tx(DBCCOMM_NODE_0, true);
    dbc_bind_enable_tx(DBCCOMM_NODE_1, true);
    app_signal_init();
    app_actuator_cmd_t snapshot = {.cmd_counter = 99u};
    st.generation = 42u;
    assert(!app_signal_read_actuator_cmd(NULL, &st));
    assert(st.generation == 42u);
    assert(!app_signal_read_actuator_cmd(&snapshot, &st));
    assert(!st.valid && st.generation == 0u && st.updated_ms == 0u);
    assert(snapshot.cmd_counter == 99u);
    assert(!app_signal_read_load0_request(&req, &st) && req == APP_LOAD0_REQUEST_INVALID);
    evb_load_outputs_t loads;
    app_signal_tick(5);
    app_actuator_state_t tx = {.load0_state = (app_load0_state_t)99};
    assert(!app_signal_write_actuator_state(NULL));
    assert(!app_signal_write_actuator_state(&tx));
    assert(!can0_evb_actuator_state_send());
    assert(!app_signal_read_state_counter(&u32, &st) && st.generation == 0);
    assert(state_attempts == 0);

    struct dbc_generated_can0_evb_actuator_cmd_t cmd = {0};
    uint8_t data[8];
    cmd.load0_request = 2;
    cmd.load1_request = 1;
    cmd.load2_request = 3;
    cmd.outputs_enabled = 1;
    cmd.cmd_counter = 7;
    cmd.blink_period_ms = 500;
    cmd.blink_on_ms = 250;
    assert(dbc_generated_can0_evb_actuator_cmd_pack(data, &cmd, sizeof(data)) == 8);
    receive0(data, DBC_GENERATED_CAN0_EVB_ACTUATOR_CMD_FRAME_ID, 8, 0, 10);
    DbcComm_CanMsgType hb = {0};
    hb.id = DBC_GENERATED_CAN1_TESTER_HEARTBEAT_FRAME_ID;
    hb.dlc = 1;
    hb.data[0] = 0x10;
    assert(dbc_bind_receive_timed(DBCCOMM_NODE_1, &hb, 0, 10));
    assert(app_signal_read_actuator_cmd(&snapshot, &st));
    assert(st.valid && st.generation == 1u && st.updated_ms == 10u);
    assert(snapshot.load0_request == RTE_LOAD_REQUEST_BLINK);
    assert(snapshot.load1_request == RTE_LOAD_REQUEST_ON);
    assert(snapshot.load2_request == RTE_LOAD_REQUEST_INVALID);
    assert(snapshot.outputs_enabled == APP_OUTPUTS_ENABLED_ON);
    assert(snapshot.blink_period_ms == 500u && snapshot.blink_on_ms == 250u);
    assert(snapshot.cmd_counter == 7u);
    app_signal_tick(10);
    loads = load_requests_run(&lamp, 10, false);
    assert(loads.load0);
    assert(loads.load1);
    assert(!loads.load2);
    loads = load_requests_run(&lamp, 300, false);
    assert(!loads.load0);
    assert(app_signal_read_load0_request(&req, &st));
    assert(req == APP_LOAD0_REQUEST_BLINK && st.valid && st.generation == 1 && st.updated_ms == 10);
    assert(app_signal_read_cmd_counter(&u32, &st) && u32 == 7);
    assert(st.generation == 1 && st.updated_ms == 10 && st.valid);
    rte_load_request_t other_request;
    assert(app_signal_read_load1_request(&other_request, &st) && other_request == RTE_LOAD_REQUEST_ON);
    assert(st.generation == 1 && st.updated_ms == 10 && st.valid);
    assert(app_signal_read_blink_period_ms(&u32, &st) && u32 == 500);
    assert(app_signal_read_outputs_enabled(&en, &st) && en == APP_OUTPUTS_ENABLED_ON);

    receive0(data, DBC_GENERATED_CAN0_EVB_ACTUATOR_CMD_FRAME_ID, 7, 0, 20);
    receive0(data, DBC_GENERATED_CAN0_EVB_ACTUATOR_CMD_FRAME_ID, 8, 1, 21);
    assert(app_signal_read_cmd_counter(&u32, &st) && u32 == 7 && st.generation == 1 && st.updated_ms == 10);

    struct dbc_generated_can0_evb_time_sync_t ts = {0};
    uint8_t tdata[8];
    ts.host_time_ms = 0xFFFFFFF0u;
    ts.sync_seq = 3;
    ts.sync_enable = 1;
    ts.sync_checksum = 0x5A;
    assert(dbc_generated_can0_evb_time_sync_pack(tdata, &ts, sizeof(tdata)) == 8);
    receive0(tdata, DBC_GENERATED_CAN0_EVB_TIME_SYNC_FRAME_ID, 8, 1, 30);
    assert(app_signal_read_host_time_ms(&u32, &st));
    assert(u32 == 0xFFFFFFF0u && st.valid);

    struct dbc_generated_can0_evb_rgb_cmd_t rgb = {0};
    uint8_t rdata[4];
    rgb.rgb_mode = 1;
    rgb.rgb_red_pct = 100;
    assert(dbc_generated_can0_evb_rgb_cmd_pack(rdata, &rgb, sizeof(rdata)) == 4);
    receive0(rdata, DBC_GENERATED_CAN0_EVB_RGB_CMD_FRAME_ID, 4, 0, 40);
    assert(app_signal_read_rgb_request_red_pct(&f32, &st));
    assert(st.valid && fabsf(f32 - 50.0f) < 1e-4f);
    assert(red_duty_pct(false, false, 0) == 50);
    assert(red_duty_pct(true, true, 300) == 30);
    assert(red_duty_pct(true, false, 0) == 0);

    assert(app_signal_write_accel_x_mg(-1234));
    assert(can1_evb_acceleration.accel_x_mg != -1234);
    int32_t local;
    assert(app_signal_read_accel_x_mg(&local, &st) && local == -1234);
    assert(can1_evb_acceleration_send());
    assert(can1_evb_acceleration.accel_x_mg == -1234);
    assert(app_signal_write_accel_x_mg(32768));
    assert(!can1_evb_acceleration_send());
    assert(can1_evb_acceleration.accel_x_mg == -1234);
    assert(app_signal_write_accel_x_mg(123));
    assert(can1_evb_acceleration_send());
    assert(can1_evb_acceleration.accel_x_mg == 123);
    assert(app_signal_write_battery_voltage(12.345f));
    assert(app_signal_read_battery_voltage(&f32, &st));
    assert(st.valid && st.generation == 0 && st.updated_ms == 0);
    assert(can1_evb_analog_inputs_send());
    assert(can1_evb_analog_inputs.battery_voltage == 12345);
    assert(app_signal_write_pot1_permille(1200));
    assert(app_signal_write_pot2_permille(456));
    assert(!can1_evb_analog_inputs_send());
    assert(can1_evb_analog_inputs.pot2_permille == 0 && analog_sent == 1);
    assert(app_signal_write_pot1_permille(70000));
    assert(!can1_evb_analog_inputs_send());
    assert(app_signal_write_pot1_permille(888));
    assert(app_signal_write_battery_voltage(60.1f));
    assert(!can1_evb_analog_inputs_send());
    assert(app_signal_write_battery_voltage(NAN));
    assert(!can1_evb_analog_inputs_send());
    assert(analog_sent == 1 && dbc_can1.tx.packErrors == 5);
    assert(can1_evb_analog_inputs.pot1_permille == 0);
    assert(can1_evb_analog_inputs.pot2_permille == 0);
    assert(can1_evb_analog_inputs.battery_voltage == 12345);
    assert(app_signal_write_battery_voltage(12.345f));
    assert(can1_evb_analog_inputs_send());
    assert(analog_sent == 2 && can1_evb_analog_inputs.pot1_permille == 888);
    assert(can1_evb_analog_inputs.pot2_permille == 456);
    assert(app_signal_write_pot1_permille(1200));
    assert(app_signal_write_uptime_ms(0xFFFFFFFFu));
    assert(can1_evb_uptime_send());
    assert(can1_evb_uptime.uptime_ms == 0xFFFFFFFFu);
    app_signal_tick(99);
    tx = (app_actuator_state_t){APP_LOAD0_STATE_FAULT, APP_LOAD1_STATE_ON,
                               APP_LOAD2_STATE_INVALID, 255, 100, 50, 0};
    const uint8_t expected[8] = {0x36, 0xff, 0x64, 0x32, 0, 0, 0, 0x6a};
    can0_evb_actuator_state.state_checksum = 0x6a; /* Existing unbound raw owner. */
    unsigned before = state_attempts;
    assert(app_signal_write_actuator_state(&tx));
    assert(state_attempts == before); /* Published is not queued or sent. */
    for (unsigned site = 0; site < 8; ++site) {
        app_actuator_state_t bad = tx;
        bad.state_counter = 27;
        switch (site) {
        case 0: bad.load0_state = (app_load0_state_t)-1; break;
        case 1: bad.load1_state = (app_load1_state_t)4; break;
        case 2: bad.load2_state = (app_load2_state_t)4; break;
        case 3: bad.state_counter = 256; break;
        case 4: bad.load0_duty_pct = 101; break;
        case 5: bad.load1_duty_pct = 256; break;
        case 6: bad.load2_duty_pct = UINT32_MAX; break;
        default: break;
        }
        app_signal_tick(100 + site);
        if (site == 7)
            assert(!app_signal_write_actuator_state(NULL));
        else
            assert(!app_signal_write_actuator_state(&bad));
        assert(can0_evb_actuator_state_send());
        assert(memcmp(expected, state_wire, sizeof(expected)) == 0);
        assert(app_signal_read_state_counter(&u32,&st) && u32 == 255 &&
               st.updated_ms == 99 && st.generation == 1);
        assert(app_signal_read_load2_duty_pct(&u32,&st) && u32 == 0 &&
               st.updated_ms == 99 && st.generation == 1);
    }
    state_result = DBC_TX_BUSY;
    tx.state_counter = 0;
    app_signal_tick(118);
    assert(app_signal_write_actuator_state(&tx));
    assert(!can0_evb_actuator_state_send());
    state_result = DBC_TX_OFFLINE;
    assert(!can0_evb_actuator_state_send());
    assert(app_signal_read_state_counter(&u32,&st) && u32 == 0 &&
           st.updated_ms == 118 && st.generation == 2);
    state_result = DBC_TX_ACCEPTED;
    assert(can0_evb_actuator_state_send() && state_wire[1] == 0);

    for (i = 0; i < 200; i++)
        dbc_bind_run();
    assert(analog_sent == 2);
    assert(app_signal_write_pot1_permille(1000));
    for (i = 0; i < 100; ++i)
        dbc_bind_run();
    assert(analog_sent == 3);
    app_signal_tick(1000);
    loads = load_requests_run(&lamp, 1000, false);
    assert(!loads.load1);
    assert(!app_signal_read_cmd_counter(&u32, &st));
    assert(u32 == 7 && st.generation == 1 && st.updated_ms == 10 && !st.valid);

    snapshot.cmd_counter = 99u;
    assert(!app_signal_read_actuator_cmd(&snapshot, &st));
    assert(snapshot.cmd_counter == 99u && !st.valid);
    assert(st.updated_ms == 10u && st.generation == 1u);

    /* Local press can operate red even with expired remote input and authority.
     * Green and blue still follow only their existing CAN inputs. */
    loads = load_requests_run(&lamp, 1001, true);
    assert(!loads.load0);
    loads = load_requests_run(&lamp, 1020, true);
    assert(!loads.load0);
    loads = load_requests_run(&lamp, 1021, true);
    assert(loads.load0);
    assert(!loads.load1);
    assert(!loads.load2);
    loads = load_requests_run(&lamp, 1022, false);
    loads = load_requests_run(&lamp, 1042, false);
    assert(!loads.load0);

    /* Aged data must not restore the command; an accepted frame publishes immediately. */
    DbcComm_CanMsgType saved = {0};
    saved.id = DBC_GENERATED_CAN0_EVB_ACTUATOR_CMD_FRAME_ID;
    saved.dlc = 8;
    memcpy(saved.data, data, 8);
    assert(!dbc_bind_receive_timed(DBCCOMM_NODE_0, &saved, 200, 800));
    assert(!app_signal_read_cmd_counter(&u32, &st));
    assert(dbc_bind_receive_timed(DBCCOMM_NODE_0, &saved, 15, 985));
    assert(app_signal_read_cmd_counter(&u32, &st) && st.updated_ms == 985);
    dbc_bind_rx_elapsed(184);
    assert(app_signal_read_cmd_counter(&u32, &st));
    dbc_bind_rx_elapsed(1);
    assert(!app_signal_read_cmd_counter(&u32, &st));
    dbc_bind_enable_rx(DBCCOMM_NODE_0, false);
    assert(!app_signal_read_host_time_ms(&u32, &st)); /* Even without a timeout. */
    dbc_bind_enable_rx(DBCCOMM_NODE_0, true);
    assert(!app_signal_read_cmd_counter(&u32, &st));

    assert(dbc_bind_receive_timed(DBCCOMM_NODE_0, &saved, 199, UINT32_MAX - 50u));
    assert(app_signal_read_actuator_cmd(&snapshot, &st));
    assert(st.updated_ms == UINT32_MAX - 50u);
    dbc_bind_rx_elapsed(1);
    assert(!app_signal_read_actuator_cmd(&snapshot, NULL));
    assert(dbc_bind_receive_timed(DBCCOMM_NODE_0, &saved, 0, 200));
    dbc_bind_enable_rx(DBCCOMM_NODE_0, false);
    dbc_bind_enable_rx(DBCCOMM_NODE_0, true);
    assert(!app_signal_read_actuator_cmd(&snapshot, NULL));

    tx_result = DBC_TX_BUSY;
    explicit_attempts = periodic_attempts = 0;
    assert(!can1_evb_analog_inputs_send());
    assert(explicit_attempts == 1);
    dbc_bind_tx_elapsed(200);
    assert(analog_sent == 3 && periodic_attempts == 1);
    for (i = 0; i < 9; ++i)
        dbc_bind_tx_elapsed(1);
    assert(periodic_attempts == 1);
    tx_result = DBC_TX_OFFLINE;
    dbc_bind_tx_elapsed(1);
    assert(periodic_attempts == 2);
    assert(analog_sent == 3);
    assert(app_signal_write_pot1_permille(777));
    tx_result = DBC_TX_ACCEPTED;
    dbc_bind_tx_elapsed(49);
    assert(analog_sent == 3 && periodic_attempts == 2);
    dbc_bind_tx_elapsed(1);
    assert(analog_sent == 4 && periodic_attempts == 3);
    assert(can1_evb_analog_inputs.pot1_permille == 777);

    /* 三路独立，INVALID 只关闭本路，BLINK 共用同一相位。 */
    assert(dbc_bind_receive_timed(DBCCOMM_NODE_1, &hb, 0, 2000));
    for (unsigned code = 0; code < 64u; ++code)
    {
        saved.data[0] = (uint8_t)(0x40u | code);
        saved.data[1] = (uint8_t)code;
        assert(dbc_bind_receive_timed(DBCCOMM_NODE_0, &saved, 0, 2000));
        assert(app_signal_read_actuator_cmd(&snapshot, NULL));
        assert(snapshot.cmd_counter == code);
        for (unsigned phase = 0; phase < 2u; ++phase)
        {
            loads = load_requests_run(&lamp, 2000u + phase * 250u, false);
            const bool actual[] = {loads.load0, loads.load1, loads.load2};
            for (unsigned channel = 0; channel < 3u; ++channel)
            {
                unsigned request = (code >> (channel * 2u)) & 3u;
                bool expected = request == 1u;
                if (request == 2u)
                    expected = phase == 0u;
                assert(actual[channel] == expected);
            }
        }
    }
    assert(app_signal_read_actuator_cmd(&snapshot, &st));
    const uint32_t generation = st.generation;
    saved.id = 0x101u;
    assert(!dbc_bind_receive_timed(DBCCOMM_NODE_0, &saved, 0, 2001));
    assert(app_signal_read_actuator_cmd(&snapshot, &st));
    assert(st.generation == generation && st.updated_ms == 2000u);
    assert(dbc_bind_init(send_shim, NULL));
    assert(!app_signal_read_actuator_cmd(&snapshot, &st));
    assert(!st.valid && st.generation == generation);
    app_signal_init();
    assert(!app_signal_read_actuator_cmd(&snapshot, &st));
    assert(st.generation == 0u && st.updated_ms == 0u);
    return 0;
}
''')
        exe = self.base / "board_test.exe"
        subprocess.run(
            ["gcc", "-std=c99", "-Wall", "-Wextra", "-I", DBC.parents[1] / "include", "-I", DBC, "-I", p.output, "-I", p.output / "rte",
             "-I", EVB, EVB / "evb_load_requests.c",
             EVB / "bcm_lamp.c", harness, DBC / "dbc_comm.c", DBC / "dbc_rx.c", DBC / "dbc_tx.c",
             # Hardware tables link against CanIf in test_hardware_export and test_evb_startup.
             *(src for src in p.output.glob("*.c") if src.name not in {"can_cfg.c", "canif_tables.c"}),
             p.output / "rte/app_signals.c", "-o", exe], check=True)
        subprocess.run([exe], check=True, timeout=5)

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_application_without_transport(self):
        # 单独测试内部信号，产品不需要保留测试字段。
        doc = self._board_project()
        binding = json.loads(Path(doc["app_bindings"]).read_text(encoding="utf-8"))
        model = json.loads((CONFIG / binding["model"]).read_text(encoding="utf-8"))
        model["signals"]["test_enable"] = {"type": "bool", "default": 0}
        (self.base / "signals.json").write_text(json.dumps(model), encoding="utf-8")
        binding["model"] = "signals.json"
        (self.base / "binding.json").write_text(json.dumps(binding), encoding="utf-8")
        doc["app_bindings"] = "binding.json"
        p = plan(doc, self.base)
        generate(p)
        harness = self.base / "local.c"
        harness.write_text(r'''
#include "app_signals.h"
#include "evb_load_requests.h"
#include <assert.h>
int main(void)
{
    bool value;
    bcm_lamp_t lamp = {0};
    app_signal_status_t st;
    app_signal_init();
    app_signal_tick(42);
    evb_load_outputs_t loads = load_requests_run(&lamp, 42, false);
    assert(!loads.load0 && !loads.load1 && !loads.load2);
    assert(!app_signal_read_test_enable(&value, &st) && !value);
    assert(app_signal_write_test_enable(false));
    assert(app_signal_read_test_enable(&value, &st) && !value);
    assert(st.updated_ms == 42 && st.generation == 1);
    assert(app_signal_write_test_enable(true));
    assert(app_signal_read_test_enable(&value, &st) && value);
    app_signal_init();
    assert(!app_signal_read_test_enable(&value, &st) && !value);
    return 0;
}
''')
        tasks = EVB
        exe = self.base / "local.exe"
        subprocess.run(["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                        "-I", p.output / "rte", "-I", tasks, tasks / "evb_load_requests.c",
                        tasks / "bcm_lamp.c", p.output / "rte/app_signals.c", harness, "-o", exe], check=True)
        subprocess.run([exe], check=True, timeout=5)

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_lamp_local_debounce_and_remote_handoff(self):
        tasks = EVB
        exe = self.base / "lamp.exe"
        subprocess.run(
            ["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-I", tasks,
             tasks / "bcm_lamp.c", "-x", "c", "-", "-o", exe],
            input=r'''
#include "bcm_lamp.h"
#include <assert.h>
#include <math.h>

int main(void)
{
    bcm_lamp_t lamp = {0};
    assert(!bcm_lamp_step(&lamp, 0, false, false));
    assert(bcm_lamp_step(&lamp, 1, false, true));
    assert(!bcm_lamp_step(&lamp, 2, false, false));

    assert(!bcm_lamp_step(&lamp, 100, true, false));
    assert(!bcm_lamp_step(&lamp, 106, false, false));
    assert(!bcm_lamp_step(&lamp, 108, true, false));
    assert(!bcm_lamp_step(&lamp, 127, true, false));
    assert(bcm_lamp_step(&lamp, 128, true, false));
    assert(bcm_lamp_step(&lamp, 129, true, true));
    assert(bcm_lamp_step(&lamp, 130, false, false));
    assert(bcm_lamp_step(&lamp, 132, true, false));
    assert(bcm_lamp_step(&lamp, 135, false, false));
    assert(bcm_lamp_step(&lamp, 154, false, false));
    assert(bcm_lamp_step(&lamp, 155, false, true)); /* falls back to fresh CAN */
    assert(!bcm_lamp_step(&lamp, 156, false, false)); /* stale CAN no longer drives */

    lamp = (bcm_lamp_t){0};
    assert(!bcm_lamp_step(&lamp, UINT32_MAX - 9u, true, false));
    assert(!bcm_lamp_step(&lamp, 9, true, false));
    assert(bcm_lamp_step(&lamp, 10, true, false));

    assert(bcm_lamp_duty_pct(true, true, 309, true, 75.0f) == 31);
    assert(bcm_lamp_duty_pct(true, true, 1000, false, 0.0f) == 100);
    assert(bcm_lamp_duty_pct(true, false, 309, true, 75.0f) == 0);
    assert(bcm_lamp_duty_pct(true, true, 1001, true, 75.0f) == 0);
    assert(bcm_lamp_duty_pct(false, true, 309, true, 24.5f) == 25);
    assert(bcm_lamp_duty_pct(false, false, 0, true, 100.0f) == 100);
    assert(bcm_lamp_duty_pct(false, false, 0, true, 100.5f) == 0);
    assert(bcm_lamp_duty_pct(false, false, 0, true, NAN) == 0);
    assert(bcm_lamp_duty_pct(false, true, 309, false, 75.0f) == 0);
    return 0;
}
''', text=True, check=True)
        subprocess.run([exe], check=True, timeout=5)

    def test_rte_draft_roundtrip_and_build(self):
        from can_dbc.gui import WebApi
        from can_dbc.session import Session
        session = Session(CONFIG / "cvm0146_evb.json")
        api = WebApi(session)
        data = api.rte_data()
        self.assertEqual(len(data["options"]), 85)
        data["model"]["local_enable"] = {"type": "bool", "default": "1"}
        data["bindings"][0]["raw_values"] = ["ON", "OFF", "BLINK", "INVALID"]
        reply = api.apply_rte(data["model"], data["bindings"])
        self.assertTrue(reply["state"]["dirty"])
        self.assertIn("app_signal_write_local_enable", session.preview()["rte/app_signals.h"])
        self.assertIn("RTE_LOAD_REQUEST_ON, RTE_LOAD_REQUEST_OFF", session.preview()["rte_comm.c"])
        data["model"]["load1_request"]["values"] = ["ON", "OFF", "BLINK", "INVALID"]
        self.assertIn("error", api.apply_rte(data["model"], data["bindings"]))
        data["model"]["load1_request"]["values"] = ["OFF", "ON", "BLINK", "INVALID"]
        data["model"]["local_enable"]["default"] = "2"
        self.assertIn("error", api.apply_rte(data["model"], data["bindings"]))
        self.assertEqual(session.rte_data()["model"]["local_enable"]["default"], "1")
        dest = self.base / "clone.json"
        self.assertTrue(session.save_as_path(dest), session.status_text)
        reopened = Session(dest)
        self.assertEqual(reopened.rte_data()["model"]["local_enable"]["default"], "1")
        reopened.set_output("clone_output")
        self.assertTrue(reopened.build(), reopened.status_text)
        self.assertIn("app_signal_write_local_enable",
                      (self.base / "clone_output/rte/app_signals.h").read_text(encoding="utf-8"))
        self.assertNotIn("local_enable", Session(CONFIG / "cvm0146_evb.json").rte_data()["model"])

    def test_rte_add_to_plain_project_and_protect_existing_files(self):
        from can_dbc.session import Session
        path = self.base / "plain.json"
        save(path, self.doc)
        session = Session(path)
        data = session.rte_data()
        self.assertFalse(data["model"])
        session.apply_rte({"local_count": {"type": "uint32_t", "default": "0"}}, [])
        collision = self.base / "plain_signals.json"
        collision.write_text("existing")
        self.assertFalse(session.save_current())
        self.assertEqual(collision.read_text(), "existing")
        self.assertTrue(session.dirty)
        self.assertTrue(session.save_as_path(self.base / "other.json"))
        reopened = Session(session.path)
        self.assertIn("local_count", reopened.rte_data()["model"])
        self.assertTrue(reopened.build(), reopened.status_text)
