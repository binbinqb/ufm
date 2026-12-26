"""FEE03c-1a. Compare two independent writers against the same cold parser."""
from collections import Counter
from copy import deepcopy
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from zlib import crc32

import test_fee_v2_media_model as model

HERE = Path(__file__).resolve().parent
V2 = HERE.parents[1] / "src/mid/nvm/fee/v2"
CFG = model.Config(lengths=((16, 17), (17, 8)))
OLD = bytes(range(17))
OTHER = b"constant"
FF = b"\xff" * 8
VALUES = {
    "normal": bytes(range(21, 38)),
    "all_ff": FF * 2 + b"\xff",
    "mixed": FF + b"new data" + b"!",
    "tag": b"x" * 12 + b"REC2!",
}
EFFECTS = ["ok", *["prefix" + str(i) for i in range(8)], "alternating", "unknown"]


def baseline():
    medium = model.initialized(CFG)
    for key, value in ((16, OLD), (17, OTHER)):
        plan = model.live_append_plan(CFG, medium.raw(), key, value, medium.physically_blank)
        medium = model.prefix(CFG, medium, plan, len(plan))[0]
    return medium


def data_first(medium, value):
    """Frozen FEE02 writer, independent of the C implementation."""
    plan = model.live_append_plan(CFG, medium.raw(), 16, value, medium.physically_blank)
    return [(p.offset, p.data) for p in plan]


def descriptor_first(medium, value):
    """Independent fixed-layout writer. Never reorder the reference writer's output."""
    if len(value) != 17 or not medium.physically_blank(1, 96, 832):
        raise ValueError("unexpected fixture")
    # Two existing slots, 24 + 8 bytes of prior data. Zone 1 is generation 2.
    desc = struct.pack("<4H", 16, len(value), 96, 1)
    operations = [(912, desc)]
    for pos in range(0, len(value), 8):
        phrase = value[pos:pos + 8].ljust(8, b"\xff")
        if phrase != FF:
            operations.append((96 + pos, phrase))
    binding = struct.pack("<IIBQH", CFG.layout, CFG.fingerprint, 1, 2, 912)
    checksum = crc32(b"REC2" + binding + desc + value)
    operations.append((920, struct.pack("<I", checksum) + b"REC2"))
    return operations


def cuts(base, plan):
    """One stable image per stopped command. No RAM state or write log goes to recovery."""
    medium = deepcopy(base)
    yield "before", medium
    for offset, phrase in plan:
        for effect in EFFECTS:
            image = deepcopy(medium)
            image.program(1, offset, phrase, effect)
            yield (offset, effect), image
        medium.program(1, offset, phrase)


def classify(medium, new):
    mount = model.mount(CFG, medium.raw(), medium.physically_blank)
    if mount.state == "historical-only":
        return "history"
    if mount.state != "current" or mount.current.ident.zone != 1:
        raise AssertionError(mount)
    current = mount.current
    if current.latest == {16: OLD, 17: OTHER}:
        if current.closed_tail:
            return "closed"
        return "old"
    if current.latest == {16: new, 17: OTHER} and not current.closed_tail:
        return "new"
    raise AssertionError("mixed or lost committed values")


def cases(base):
    for name, value in VALUES.items():
        first = data_first(base, value)
        second = descriptor_first(base, value)
        # Exact locations, bytes and wear must match, including skipped all-FF phrases.
        if sorted(first) != sorted(second) or first[-1] != second[-1]:
            raise AssertionError("different persistent formats")
        for label, plan in (("data", first), ("desc", second)):
            for cut, medium in cuts(base, plan):
                yield name, label, cut, medium, classify(medium, value)
    # Negative controls: post-commit corruption, old record damage, hidden later claim.
    complete = deepcopy(base)
    for offset, phrase in descriptor_first(base, VALUES["normal"]):
        complete.program(1, offset, phrase)
    for offset in (64, 88, 96, 113, 912, 920, 924):
        image = deepcopy(complete)
        image.pages[1][offset] ^= 1
        yield "corrupt", "guard", offset, image, classify(image, VALUES["normal"])
    image = deepcopy(base)
    image.program(1, *descriptor_first(base, VALUES["normal"])[0])
    image.program(1, 904, b"xxxxREC2")
    yield "corrupt", "guard", "hidden", image, classify(image, VALUES["normal"])


def byte_list(data):
    return ",".join(str(x) for x in data)


def generate(path):
    """Emit sparse read-only test vectors, including physically occupied invisible FF."""
    base = baseline()
    text = ["static const uint8_t initial[3][1024] = {"]
    for page in base.pages:
        text.append("{" + byte_list(page) + "},")
    text += ["};", "static const order_case_t vectors[] = {"]
    for name, label, cut, medium, result in cases(base):
        changes = []
        for off in sorted(medium.used[1]):
            data = medium.pages[1][off:off + 8]
            if off not in base.used[1] or data != base.pages[1][off:off + 8]:
                changes.append("{%d,{%s}}" % (off, byte_list(data)))
        if len(changes) > 6 or any(medium.pages[i] != base.pages[i] for i in (0, 2)):
            raise AssertionError("vector outside isolated region")
        patch = ",".join(changes) or "{0,{0}}"
        text.append("{%d,%d,EXPECT_%s,{%s}}," %
                    (len(changes), int(1 in medium.unreadable), result.upper(), patch))
    text.append("};")
    text.append("static const order_plan_t plans[] = {")
    for value in VALUES.values():
        plan = descriptor_first(base, value)
        writes = ",".join("{%d,{%s}}" % (off, byte_list(data)) for off, data in plan)
        text.append("{{%s},%d,{%s}}," % (byte_list(value), len(plan), writes))
    text.append("};")
    path.write_text("\n".join(text) + "\n", encoding="ascii")


class OrderTest(unittest.TestCase):
    def test_recovery(self):
        totals = {}
        for name, label, cut, medium, result in cases(baseline()):
            with self.subTest(name=name, order=label, cut=cut):
                if label == "guard":
                    self.assertEqual(result, "history")
                    continue
                totals.setdefault((name, label), Counter())[result] += 1
                if cut == (920, "ok"):
                    self.assertEqual(result, "new")
                else:
                    self.assertNotEqual(result, "new")
                if cut == "before":
                    self.assertEqual(result, "old")
                elif cut[1] == "unknown":
                    self.assertEqual(result, "history")
                elif cut[0] == 920:
                    if cut[1] != "ok":
                        self.assertEqual(result, "history")
                elif cut[1] == "ok" and label == "desc":
                    expected = "closed"
                    if name == "tag" and cut[0] in (104, 112):
                        expected = "history"
                    self.assertEqual(result, expected)
        for key, counts in totals.items():
            print(*key, dict(counts))
        self.assertGreater(totals["normal", "desc"]["closed"], totals["normal", "data"]["closed"])
        self.assertEqual(totals["all_ff", "desc"], totals["all_ff", "data"])

    def test_matched_faults(self):
        # Pair by physical phrase and effect, not by time. Order changes the prior writes.
        base = baseline()
        for name, value in VALUES.items():
            outcomes = []
            for writer in (data_first, descriptor_first):
                plan = writer(base, value)
                rows = {}
                for cut, medium in cuts(base, plan):
                    rows[cut] = classify(medium, value)
                    if rows[cut] == "closed":
                        retry = model.live_append_plan(CFG, medium.raw(), 16, OLD,
                                                       medium.physically_blank)
                        self.assertIsNone(retry)
                outcomes.append(rows)
            left, right = outcomes
            self.assertEqual(left.keys(), right.keys())
            changes = Counter((left[k], right[k]) for k in left if left[k] != right[k])
            expected = {"normal": 30, "all_ff": 0, "mixed": 20, "tag": 20}
            self.assertEqual(changes[("history", "closed")], expected[name])
            self.assertEqual(sum(changes.values()), expected[name])
            print(name, "paired changes", dict(changes))

    def test_descriptor_is_not_a_commit(self):
        # An incomplete program may leave a syntactically plausible descriptor.
        # No attempt to guess the intended key or to issue a repair on boot.
        base = baseline()
        before = base.raw()
        for target in (16, 17):
            desc = struct.pack("<4H", target, dict(CFG.lengths)[target], 96, 1)
            image = deepcopy(base)
            image.program(1, 912, desc)
            self.assertEqual(classify(image, VALUES["normal"]), "closed")
            # A commit which looks erased but is physically occupied is not proof.
            image.program(1, 920, FF, "prefix0")
            self.assertEqual(classify(image, VALUES["normal"]), "history")
            self.assertEqual(image.raw()[0], before[0])
            self.assertEqual(image.raw()[2], before[2])

    def test_actual_scanner(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)
            generate(target / "order_vectors.h")
            exe = target / "order.exe"
            subprocess.run(["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-I", target, "-I", V2, HERE / "fee_v2_order.c",
                            V2 / "fee_v2_format.c", V2 / "fee_v2_scan.c", V2 / "fee_v2_append.c", "-o", exe],
                           check=True, timeout=40)
            subprocess.run([exe], check=True, timeout=15)


if __name__ == "__main__":
    unittest.main()
