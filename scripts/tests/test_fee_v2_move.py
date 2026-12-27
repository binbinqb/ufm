"""FEE03c-2b. Compare actual C programs with the independent migration writer."""
from pathlib import Path
import subprocess
import tempfile
import unittest

import test_fee_v2_migration as oracle

V2 = oracle.V2
model = oracle.model
order = oracle.order
CFG = oracle.CFG


def cases():
    for _, source in oracle.sources():
        yield source
    for value in order.VALUES.values():
        image = order.baseline()
        for off, data in order.descriptor_first(image, value):
            image.program(1, off, data)
        yield image
    plan = oracle.migration(CFG, image)
    yield model.prefix(CFG, image, plan, len(plan))[0]
    yield model.initialized(CFG)
    image = model.initialized(CFG)
    actions = model.live_append_plan(CFG, image.raw(), 17, order.OTHER, image.physically_blank)
    yield model.prefix(CFG, image, actions, len(actions))[0]
    # Admission failures: already sealed, partial preparation and exhausted generation.
    for cut in (24, 12, 23):
        base = order.baseline()
        yield model.prefix(CFG, base, oracle.migration(CFG, base), cut)[0]
    g = model.MAX_GEN - 1
    image = model.install(CFG, model.Medium(), model.Identity(0, g-1, 2, g-2, 1, g-3), {})
    yield model.install(CFG, image, model.Identity(1, g, 0, g-1, 2, g-2), {})


def generate(path):
    text = ["static const fixture_t fixtures[] = {"]
    for i, source in enumerate(cases()):
        writes = []
        if i < 11:
            actions = oracle.migration(CFG, source)
            writes = actions[:-2]
            assert all(a.kind == "program" for a in writes)
            assert len(writes) <= 24
        else:
            try:
                oracle.migration(CFG, source)
            except ValueError:
                pass
            else:
                raise AssertionError("invalid fixture admitted")
        pages = order.byte_list(b"".join(source.pages))
        plan = ",".join("{%d,%d,{%s}}" % (a.zone, a.offset, order.byte_list(a.data)) for a in writes)
        if not plan:
            plan = "{0,0,{0}}"
        text.append("{{%s},%d,{%s}}," % (pages, len(writes), plan))
    text.append("};")
    path.write_text("\n".join(text) + "\n", encoding="ascii")


class Move(unittest.TestCase):
    def test_transactions(self):
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder)
            generate(dest / "move_vectors.h")
            exe = dest / "move.exe"
            subprocess.run([*oracle.job.FLAGS, "-I", V2, "-I", dest,
                            Path(__file__).with_name("fee_v2_move_test.c"),
                            V2 / "fee_v2_format.c", V2 / "fee_v2_scan.c",
                            V2 / "fee_v2_move.c", "-o", exe], check=True)
            subprocess.run([exe], check=True, timeout=90)


if __name__ == "__main__":
    unittest.main()
