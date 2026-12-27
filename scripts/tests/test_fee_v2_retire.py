"""FEE03c-2c. Independently predict all three zone images after each C transaction."""
from pathlib import Path
import subprocess
import tempfile
import unittest

import test_fee_v2_migration as oracle

V2 = oracle.V2
CFG = oracle.CFG
model = oracle.model


def generate(path):
    _, medium = next(oracle.sources())
    images = [medium.raw()]
    for value in (b"cycle001", b"cycle002", b"cycle003"):
        plan = oracle.migration(CFG, medium)
        sealed, _ = model.prefix(CFG, medium, plan, len(plan) - 2)
        images.append(sealed.raw())
        medium, _ = model.prefix(CFG, medium, plan, len(plan))
        images.append(medium.raw())
        append = model.live_append_plan(CFG, medium.raw(), 17, value, medium.physically_blank)
        medium, _ = model.prefix(CFG, medium, append, len(append))
        images.append(medium.raw())

    rows = ["static const uint8_t images[][3072] = {"]
    for image in images:
        rows.append("{" + oracle.order.byte_list(b"".join(image)) + "},")
    rows.append("};")
    path.write_text("\n".join(rows) + "\n", encoding="ascii")


class Retire(unittest.TestCase):
    def test_c_transactions(self):
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder)
            generate(dest / "retire_vectors.h")
            exe = dest / "retire.exe"
            sources = [V2 / ("fee_v2_" + name + ".c") for name in
                       ("format", "scan", "append", "move", "retire")]
            subprocess.run([*oracle.job.FLAGS, "-I", V2, "-I", dest,
                            Path(__file__).with_name("fee_v2_retire_test.c"),
                            *sources, "-o", exe], check=True)
            subprocess.run([exe], check=True, timeout=90)


if __name__ == "__main__":
    unittest.main()
