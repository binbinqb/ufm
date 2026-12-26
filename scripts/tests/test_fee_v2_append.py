"""FEE03b actual C append and independent byte-image/physical-proof oracles."""
from collections import Counter
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

import test_fee_v2_media_model as oracle
from test_fee_v2_job import FEE, FLAGS, GEO, Geometry, make_zone
from test_fee_v2_job import frame as media_frame

HARNESS = Path(__file__).with_name("fee_v2_append_host.c")
MOUNT_STATES = (
    "invalid-config", "unknown", "virgin", "incomplete",
    "historical-only", "current", "retire-pending", "precommit-pending",
)
BUSY, SUCCESS, REJECTED, FAILED, UNKNOWN, CANCELLED = range(6)


def request_fixture(geo, pages, used, key, value, plan, unreadable=()):
    body = media_frame(pages, used, unreadable)[:-1]
    body += struct.pack("<HH", key, len(value)) + value
    body += struct.pack("<H", len(plan))
    body += b"".join(struct.pack("<BH", p.zone, p.offset) + p.data for p in plan)
    return geo.header() + body


def plan_for(geo, identity, key, value, entries, offset):
    """Independent fixed-byte fixture for pages beyond the 1 KiB oracle."""
    zone, generation, *_ = identity
    slot = geo.span - 80 - 16 * entries
    wire = struct.pack("<HHHH", key, len(value), offset, 1)
    payload = value + b"\xff" * (oracle.align8(len(value)) - len(value))
    commit = (b"REC2" + struct.pack("<IIBQH", geo.layout, geo.fingerprint(),
                                  zone, generation, slot) + wire + value)
    tag = struct.pack("<I", oracle.crc(commit)) + b"REC2"
    return (oracle.phrase_actions(zone, slot, wire)
            + oracle.phrase_actions(zone, offset, payload)
            + oracle.phrase_actions(zone, slot + 8, tag))


def install_after(geo, pages, used, plan):
    pages = [bytearray(p) for p in pages]
    used = [set(u) for u in used]
    for p in plan:
        assert p.offset not in used[p.zone]
        assert pages[p.zone][p.offset:p.offset + 8] == b"\xff" * 8
        pages[p.zone][p.offset:p.offset + 8] = p.data
        used[p.zone].add(p.offset)
    return media_frame(pages, used)[:-2]


def restore(raw, used, unreadable):
    medium = oracle.Medium()
    medium.pages = [bytearray(p) for p in raw]
    medium.used = [set(u) for u in used]
    medium.unreadable = set(unreadable)
    return medium


class FeeV2Append(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.tmp = Path(cls.temp.name)
        cls.exe = cls.tmp / "append.exe"
        subprocess.run([
            *FLAGS, "-I", str(FEE), str(HARNESS),
            str(FEE / "fee_v2_format.c"), str(FEE / "fee_v2_scan.c"),
            str(FEE / "fee_v2_append.c"), "-o", str(cls.exe),
        ], cwd=cls.tmp, check=True)

    def run_case(self, geo, pages, used, key, value, plan, mode="happy", unreadable=()):
        fixture = self.tmp / "append-input.bin"
        snapshots = self.tmp / "append-cold.bin"
        fixture.write_bytes(request_fixture(geo, pages, used, key, value, plan, unreadable))
        p = subprocess.run([
            str(self.exe), str(fixture), str(snapshots), mode,
        ], cwd=self.tmp, capture_output=True, text=True, timeout=360)
        self.assertEqual(p.returncode, 0, (p.stdout[-2500:], p.stderr))
        lines = p.stdout.splitlines()
        summary = lines[-1].split()
        self.assertEqual(summary[0], "summary")
        self.assertLessEqual(int(summary[3]), 64)
        self.assertLessEqual(int(summary[4]), 1024)
        snapshot_data = snapshots.read_bytes()
        span = geo.span
        raw_bytes = span * 3
        size = raw_bytes + raw_bytes // 8
        rows = []
        self.assertEqual(len(snapshot_data), size * (len(lines) - 1))
        for i, line in enumerate(lines[:-1]):
            parts = line.split()
            self.assertEqual(parts[0], "row")
            item = {
                "kind": parts[1], "point": int(parts[2]), "step": int(parts[3]),
                "status": int(parts[4]), "attempted": int(parts[5]),
                "changed": int(parts[6]), "commit": int(parts[7]),
                "last_program": int(parts[8]), "calls": int(parts[9]),
                "attempts": int(parts[10]), "launches": int(parts[11]),
                "faults": int(parts[12]), "mount": MOUNT_STATES[int(parts[13])],
                "roles": tuple(map(int, parts[14:17])), "refs": parts[17:],
            }
            data = snapshot_data[i * size:(i + 1) * size]
            item["data"] = data
            raw = [data[z * span:(z + 1) * span] for z in range(3)]
            occupied = data[raw_bytes:]
            physical = [set(j * 8 for j, x in enumerate(
                occupied[z * span // 8:(z + 1) * span // 8]) if x) for z in range(3)]
            # Every raw/proof snapshot on the original geometry is independently
            # interpreted from media bytes, never from the append's result/map.
            if geo == GEO:
                medium = restore(raw, physical, unreadable)
                expected = oracle.mount(oracle.CFG, medium.raw(), medium.physically_blank)
                with self.subTest(kind=item["kind"], point=item["point"], step=item["step"]):
                    self.assertEqual(item["mount"], expected.state)
                    roles = tuple(255 if a is None else a.ident.zone for a in (
                        expected.current, expected.previous, expected.historical))
                    self.assertEqual(item["roles"], roles)
                    refs = {}
                    if expected.current is not None:
                        active = raw[expected.current.ident.zone]
                        for j in range(expected.current.entries):
                            slot = oracle.FIRST_SLOT - 16 * j
                            k, _, off, _ = struct.unpack_from("<HHHH", active, slot)
                            refs[k] = f"{off}:{slot}"
                    self.assertEqual(item["refs"], [refs.get(k, "65535:65535") for k, _ in geo.lengths])
            # No writes in any non-target domain: neither raw bytes nor physical
            # phrase evidence may change. Rejected cases have no planned writes.
            target = None
            if plan:
                target = plan[0].zone
            for z in range(3):
                if z != target:
                    self.assertEqual(raw[z], bytes(pages[z]))
                    self.assertEqual(physical[z], used[z])
            if item["status"] == SUCCESS:
                self.assertEqual(item["mount"], "current")
                self.assertEqual(data, install_after(geo, pages, used, plan))
            rows.append(item)
        final = [r for r in rows if r["kind"] == "success"]
        self.assertEqual(len(final), 1)
        if plan:
            self.assertEqual(final[0]["status"], SUCCESS)
            self.assertEqual(final[0]["attempts"], len(plan))
            self.assertTrue(final[0]["commit"])
        else:
            self.assertEqual(final[0]["status"], REJECTED)
            self.assertEqual(final[0]["attempts"], 0)
            self.assertEqual(final[0]["data"], media_frame(pages, used)[:-2])
        counts = Counter(r["kind"] for r in rows)
        print(f"FEE03b span={span}, key={key}, len={len(value)}, mode={mode}: "
              f"steps={summary[1]}, callbacks={summary[2]}, max read/probe={summary[3]}/{summary[4]}, "
              f"exact phrases={len(plan)}, cold cuts={dict(counts)}")
        return rows

    def run_oracle(self, medium, key, value, mode="happy"):
        plan = oracle.live_append_plan(oracle.CFG, medium.raw(), key, value, medium.physically_blank)
        if plan is None:
            plan = []
        else:
            # The frozen legacy oracle places the descriptor just before commit.
            plan = [plan[-2], *plan[:-2], plan[-1]]
        return self.run_case(GEO, medium.pages, medium.used, key, value, plan, mode, medium.unreadable)

    def test_01_success_all_ff_and_unaligned_update(self):
        for key, value in ((1, b"\xff" * 3), (2, b"ABCDEFGH"), (3, b"123456789")):
            rows = self.run_oracle(oracle.initialized(), key, value, "cuts")
            # Ordinary interrupted updates retain the previously committed prefix.
            for r in rows:
                if r["kind"] == "cut" and r["launches"] and not r["commit"]:
                    self.assertEqual(r["mount"], "current")
        self.run_oracle(oracle.initialized(), 3, b"\xff" * 8 + b"X", "cuts")
        medium = oracle.with_values()
        self.run_oracle(medium, 2, b"abcdefgh", "cuts")

    def test_02_every_program_fault_callback_and_cancel(self):
        # Several payload phrases with a non-FF last partial phrase exercise
        # descriptor -> data -> commit, plus cold visibility before ACK.
        rows = self.run_oracle(oracle.with_values(), 3, b"123456789", "exhaustive")
        counts = Counter(r["kind"] for r in rows)
        for name in ("reject", "torn", "unknown", "invalid-program", "bad-ok"):
            self.assertEqual(counts[name], 4)
        self.assertEqual(counts["late"], 8)
        self.assertGreater(counts["io-fail"], 0)
        self.assertGreater(counts["read-mismatch"], 0)
        self.assertGreater(counts["cancel"], 0)
        late_commit = [r for r in rows if r["kind"] == "late" and r["commit"]]
        self.assertEqual(len(late_commit), 2)
        for r in late_commit:
            self.assertEqual(r["mount"], "current")
            self.assertEqual(r["status"], UNKNOWN)
        for r in rows:
            if r["kind"] in ("reject", "torn", "bad-ok", "io-fail", "read-mismatch") and r["commit"]:
                # Commit prelaunch rejection cannot create the new record; all
                # other post-launch failures are unresolved until a cold mount.
                if r["kind"] != "reject":
                    self.assertEqual(r["status"], UNKNOWN)
            if r["kind"] == "cancel":
                self.assertEqual(r["status"], UNKNOWN if r["commit"] else CANCELLED)
                self.assertEqual(r["changed"], bool(r["launches"]))
                if not r["commit"]:
                    self.assertEqual(r["mount"], "current")
            if r["kind"] == "reject":
                # Even a refusal of the first data phrase leaves a descriptor.
                self.assertEqual(r["status"], FAILED if r["launches"] else REJECTED)
                self.assertEqual(r["changed"], bool(r["launches"]))
                self.assertEqual(r["mount"], "current")

    def test_03_padding_and_rejected_admission(self):
        self.run_oracle(oracle.initialized(), 3, b"123456789", "padding")
        self.run_oracle(oracle.initialized(), 99, b"A")
        self.run_oracle(oracle.initialized(), 2, b"short")
        self.run_oracle(oracle.initialized(), 1, b"")
        self.run_oracle(oracle.Medium(), 2, b"ABCDEFGH")
        medium = oracle.initialized()
        medium.used[1].add(64)  # Byte FF yet physical phrase consumed.
        self.run_oracle(medium, 1, b"\xff" * 3)
        medium = oracle.initialized()
        medium.used[2].add(0)  # Blank-looking spare not physically blank.
        self.run_oracle(medium, 1, b"\xff" * 3)
        medium = oracle.initialized()
        medium.unreadable.add(2)
        self.run_oracle(medium, 2, b"ABCDEFGH")
        medium = oracle.with_values()
        plan = oracle.live_append_plan(oracle.CFG, medium.raw(), 3, b"123456789", medium.physically_blank)
        closed, _ = oracle.prefix(oracle.CFG, medium, plan, len(plan) - 1)
        self.assertTrue(oracle.mount(oracle.CFG, closed.raw(), closed.physically_blank).current.closed_tail)
        self.run_oracle(closed, 2, b"ABCDEFGH")
        medium = oracle.with_values()
        rotation = oracle.rotate_plan(oracle.CFG, medium.raw(), medium.physically_blank)
        retirement, _ = oracle.prefix(oracle.CFG, medium, rotation, len(rotation) - 2)
        self.assertEqual(oracle.mount(oracle.CFG, retirement.raw(), retirement.physically_blank).state, "retire-pending")
        self.run_oracle(retirement, 2, b"ABCDEFGH")
        precommit, _ = oracle.prefix(oracle.CFG, medium, rotation, len(rotation) - 4)
        self.assertEqual(oracle.mount(oracle.CFG, precommit.raw(), precommit.physically_blank).state, "precommit-pending")
        self.run_oracle(precommit, 2, b"ABCDEFGH")

    def test_04_exact_capacity_and_exhaustion(self):
        medium = oracle.initialized()
        for i in range(35):
            plan = oracle.live_append_plan(oracle.CFG, medium.raw(), 2,
                                           bytes((i + 1,)) * 8, medium.physically_blank)
            self.assertIsNotNone(plan)
            medium, _ = oracle.prefix(oracle.CFG, medium, plan, len(plan))
        pending = b"ABCDEFGH"
        plan = oracle.live_append_plan(oracle.CFG, medium.raw(), 2, pending, medium.physically_blank)
        self.assertIsNotNone(plan)
        self.run_oracle(medium, 2, pending)
        full, _ = oracle.prefix(oracle.CFG, medium, plan, len(plan))
        self.assertIsNone(oracle.live_append_plan(oracle.CFG, full.raw(), 2, pending, full.physically_blank))
        self.run_oracle(full, 2, pending)

    def test_05_page_crossing_and_largest_valid_payload(self):
        for geo, length, existing in (
            (Geometry(0x11223344, 2048, (0x1000, 0x6000, 0xe000), ((1, 920),)), 920, True),
            (Geometry(0x11223345, 43008, (0, 44032, 87040), ((1, 21408),)), 21408, False),
        ):
            ident = (1, 2, 0, 1, 255, 0)
            old = make_zone(geo, (0, 1, 255, 0, 255, 0), {})
            prior = []
            if existing:
                prior = [(1, b"A" * length)]
            active = make_zone(geo, ident, {}, prior)
            pages = [old[0], active[0], bytearray(b"\xff" * geo.span)]
            used = [old[1], active[1], set()]
            value = b"B" * length
            off = 64
            if existing:
                off += oracle.align8(length)
            plan = plan_for(geo, ident, 1, value, int(existing), off)
            rows = self.run_case(geo, pages, used, 1, value, plan)
            final = rows[-1]
            self.assertEqual(final["roles"][:2], (1, 0))
            self.assertEqual(final["refs"], [f"{off}:{geo.span - 80 - 16 * int(existing)}"])

    def test_06_max_generation_forbids_append(self):
        geo = GEO
        maximum = oracle.MAX_GEN
        old = make_zone(geo, (0, maximum - 1, 2, maximum - 2, 1, maximum - 3), {})
        active = make_zone(geo, (1, maximum, 0, maximum - 1, 2, maximum - 2), {})
        pages = [old[0], active[0], bytearray(b"\xff" * geo.span)]
        used = [old[1], active[1], set()]
        self.assertEqual(oracle.mount(oracle.CFG, restore(pages, used, ()).raw(),
                                      restore(pages, used, ()).physically_blank).state, "current")
        self.run_case(geo, pages, used, 2, b"ABCDEFGH", [])


if __name__ == "__main__":
    unittest.main(verbosity=2)
