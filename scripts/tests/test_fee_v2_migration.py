"""FEE03c-2a. Independent checkpoint writer, shared cold reader, real C replay."""
from collections import Counter
from copy import deepcopy
from pathlib import Path
from struct import pack
import subprocess
import tempfile
import unittest
from zlib import crc32

import test_fee_v2_job as job
import test_fee_v2_order as order
import test_fee_v2_media_model as model

CFG = order.CFG
V2 = order.V2


def migration(cfg, medium):
    state = model.mount(cfg, medium.raw(), medium.physically_blank)
    if state.state != "current":
        raise ValueError("no verified source")
    parent = state.current.ident
    previous = state.previous.ident
    if parent.gen >= model.MAX_GEN - 1:
        raise ValueError("no writable next generation")
    target, = set(range(3)) - {parent.zone, previous.zone}
    if not medium.physically_blank(target, 0, 1024):
        raise ValueError("scratch not blank")
    values = state.current.latest
    reserve = max(16 + model.align8(n) for _, n in cfg.lengths)
    if sum(16 + model.align8(len(v)) for v in values.values()) + reserve > 864:
        raise ValueError("insufficient reserve")

    geo = job.Geometry(cfg.layout, 1024, (0, 1024, 2048), cfg.lengths)
    identity = (target, parent.gen + 1, parent.zone, parent.gen, previous.zone, previous.gen)
    header = job.header_bytes(geo, identity, values)
    plan = []

    def write(offset, data):
        if data != order.FF:
            plan.append(model.Action("program", target, offset, data))

    for start in (0, 960):
        for pos in range(0, 48, 8):
            write(start + pos, header[pos:pos + 8])

    # The new checkpoint is compacted in key order, independent of source slots.
    offset = 64
    slot = 944
    for key, length in cfg.lengths:
        if key not in values:
            continue
        value = values[key]
        desc = pack("<4H", key, length, offset, 1)
        write(slot, desc)
        for pos in range(0, length, 8):
            write(offset + pos, value[pos:pos + 8].ljust(8, b"\xff"))
        binding = pack("<IIBQH", cfg.layout, geo.fingerprint(), target, parent.gen + 1, slot)
        checksum = crc32(b"REC2" + binding + desc + value)
        write(slot + 8, pack("<I", checksum) + b"REC2")
        offset += model.align8(length)
        slot -= 16

    for pos in (48, 56):
        for start in (0, 960):
            write(start + pos, header[pos:pos + 8])
    plan.append(model.Action("verify", target, retire=previous.zone))
    plan.append(model.Action("erase", previous.zone, retire=target))
    return plan


def sources():
    source = order.baseline()
    for off, data in order.descriptor_first(source, order.VALUES["normal"])[:-1]:
        source.program(1, off, data)
        yield off, deepcopy(source)


def cuts(source):
    plan = migration(CFG, source)
    for label, image in model.all_cuts(CFG, source, plan):
        state = model.mount(CFG, image.raw(), image.physically_blank)
        yield label, image, state


def generate(path):
    # Store only changed phrases between consecutive images within each batch.
    rows = []
    patches = []
    for _, source in sources():
        last = {}
        for _, image, state in cuts(source):
            current = {}
            for zone, page in enumerate(image.pages):
                for off in range(0, 1024, 8):
                    data = bytes(page[off:off + 8])
                    used = off in image.used[zone]
                    if used or data != order.FF:
                        current[zone * 1024 + off] = (data, used)
            first = len(patches)
            for address in sorted(last.keys() | current.keys()):
                if last.get(address) == current.get(address):
                    continue
                data, used = current.get(address, (order.FF, False))
                patches.append("{%d,%d,{%s}}," % (address, used, order.byte_list(data)))
            last = current
            roles = [s.ident.zone if s else 255 for s in
                     (state.current, state.previous, state.historical, state.retire)]
            flags = sum(1 << z for z in image.unreadable)
            name = state.state.upper().replace("-", "_")
            rows.append("{%d,%d,%d,FEE_V2_MOUNT_%s,%s}," %
                        (first, len(patches), flags, name, order.byte_list(roles)))
    if len(patches) > 65535 or len(rows) != 804:
        raise ValueError("unexpected replay geometry")
    text = ["static const change_t changes[] = {", *patches, "};",
            "static const sample_t samples[] = {", *rows, "};"]
    path.write_text("\n".join(text) + "\n", encoding="ascii")


class Migration(unittest.TestCase):
    def test_closed_source(self):
        for off, source in sources():
            plan = migration(CFG, source)
            self.assertEqual([a.offset for a in plan[12:20]], [944, 64, 72, 80, 952, 928, 88, 936])
            counts = Counter()
            for label, image, state in cuts(source):
                counts[state.state] += 1
                self.assertEqual(image.pages[1], source.pages[1])
                self.assertEqual(image.used[1], source.used[1])
                if state.current:
                    self.assertEqual(state.current.latest, {16: order.OLD, 17: order.OTHER})
                if label.startswith("cut-"):
                    index = int(label[4:])
                    if index in (0, 26):
                        self.assertEqual(state.state, "current")
                    elif index < 12 or index == 23:
                        self.assertEqual(state.state, "historical-only")
                    elif index <= 22:
                        self.assertEqual(state.state, "precommit-pending")
                    else:
                        self.assertEqual(state.state, "retire-pending")
                if state.state != "current":
                    self.assertIsNone(model.live_append_plan(CFG, image.raw(), 16,
                                       order.VALUES["normal"], image.physically_blank))
            print(off, counts)
            self.assertEqual(counts, {"current": 3, "precommit-pending": 72,
                                      "historical-only": 121, "retire-pending": 5})
            legacy = model.rotate_plan(CFG, source.raw(), source.physically_blank)
            expected, _ = model.prefix(CFG, source, legacy, len(legacy))
            final, _ = model.prefix(CFG, source, plan, len(plan))
            self.assertIsNotNone(model.live_append_plan(CFG, final.raw(), 16,
                                 order.VALUES["normal"], final.physically_blank))
            self.assertEqual(final.raw(), expected.raw())
            self.assertEqual(final.used, expected.used)

    def test_compaction_and_second_rotation(self):
        source = order.baseline()
        for off, data in order.descriptor_first(source, order.VALUES["mixed"]):
            source.program(1, off, data)
        for target in (2, 0):
            plan = migration(CFG, source)
            self.assertEqual(plan[12].offset, 944)
            self.assertEqual(plan[12].data, pack("<4H", 16, 17, 64, 1))
            self.assertEqual(plan[13].offset, 72)  # The first phrase is all FF.
            source, _ = model.prefix(CFG, source, plan, len(plan))
            state = model.mount(CFG, source.raw(), source.physically_blank)
            self.assertEqual(state.current.ident.zone, target)
            self.assertEqual(state.current.entries, 2)
            self.assertEqual(state.current.latest, {16: order.VALUES["mixed"], 17: order.OTHER})

    def test_boundaries(self):
        for generation in (model.MAX_GEN - 1, model.MAX_GEN):
            image = model.Medium()
            image = model.install(CFG, image, model.Identity(0, generation - 1, 2, generation - 2,
                                                     1, generation - 3), {})
            image = model.install(CFG, image, model.Identity(1, generation, 0, generation - 1,
                                                     2, generation - 2), {})
            with self.assertRaisesRegex(ValueError, "generation"):
                migration(CFG, image)
        exact = model.Config(lengths=((1, 416),))
        image = model.initialized(exact)
        value = b"\xff" * 416
        actions = model.live_append_plan(exact, image.raw(), 1, value, image.physically_blank)
        image, _ = model.prefix(exact, image, actions, len(actions))
        plan = migration(exact, image)
        end, _ = model.prefix(exact, image, plan, len(plan))
        self.assertEqual(model.mount(exact, end.raw(), end.physically_blank).current.latest[1], value)
        with self.assertRaises(ValueError):
            migration(model.Config(lengths=((1, 417),)), image)

    def test_wrong_generation_and_dirty_target(self):
        image = order.baseline()
        image = model.install(CFG, image, model.Identity(2, 4, 1, 3, 0, 2), {})
        with self.assertRaises(ValueError):
            migration(CFG, image)
        image = order.baseline()
        image.program(2, 64, order.FF, "prefix0")
        with self.assertRaises(ValueError):
            migration(CFG, image)

    def test_c_replay(self):
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder)
            generate(dest / "migration_vectors.h")
            exe = dest / "migration.exe"
            subprocess.run([*job.FLAGS, "-I", V2, "-I", dest,
                            Path(__file__).with_name("fee_v2_migration.c"),
                            V2 / "fee_v2_format.c", V2 / "fee_v2_scan.c", "-o", exe], check=True)
            subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
