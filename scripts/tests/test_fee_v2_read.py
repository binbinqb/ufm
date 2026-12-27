"""FEE03f. Independently generated cold images for private record reads."""
from pathlib import Path
import subprocess
import tempfile
import unittest

import test_fee_v2_migration as oracle

V2 = oracle.V2
CFG = oracle.CFG
model = oracle.model
order = oracle.order


def generate(path):
    images = [model.Medium(), model.initialized(CFG), order.baseline()]
    subset = model.initialized(CFG)
    initial = model.live_append_plan(CFG, subset.raw(), 17, order.OTHER, subset.physically_blank)
    subset, _ = model.prefix(CFG, subset, initial, len(initial))
    images.extend(image for _, image in oracle.sources())
    for value in order.VALUES.values():
        image = order.baseline()
        for offset, data in order.descriptor_first(image, value):
            image.program(1, offset, data)
        images.append(image)
    source = images[3]
    plan = oracle.migration(CFG, source)
    for cut in (1, 12, 22, 23, 24, 26):
        images.append(model.prefix(CFG, source, plan, cut)[0])

    images.append(subset)
    lines = ["static const fixture_t fixtures[] = {"]
    for medium in images:
        state = model.mount(CFG, medium.raw(), medium.physically_blank)
        values = {}
        if state.current:
            values = state.current.latest
        name = state.state.upper().replace("-", "_")
        lines.append("{{%s},FEE_V2_MOUNT_%s,%d,{%s},{%s}}," %
                     (order.byte_list(b"".join(medium.raw())), name, int(16 in values),
                      order.byte_list(values.get(16, b"\0")), order.byte_list(values.get(17, b"\0"))))
    lines.append("};")
    geo = oracle.job.Geometry(CFG.layout, 3072, (0, 3072, 6144), ((15, 8), (16, 1201)))
    payload = bytes(i % 251 for i in range(1201))
    pages, _, _ = oracle.job.older_and_newer(geo, [(15, b"unalign!"), (16, payload)])
    lines.append("static const uint8_t large_image[] = {" + order.byte_list(b"".join(pages)) + "};")
    path.write_text("\n".join(lines) + "\n", encoding="ascii")


class Read(unittest.TestCase):
    def test_read(self):
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder)
            generate(dest / "read_vectors.h")
            exe = dest / "read.exe"
            subprocess.run([*oracle.job.FLAGS, "-I", V2, "-I", dest,
                            Path(__file__).with_name("fee_v2_read_test.c"),
                            V2 / "fee_v2_format.c", V2 / "fee_v2_scan.c", V2 / "fee_v2_read.c",
                            "-o", exe], check=True)
            subprocess.run([exe], check=True, timeout=45)


if __name__ == "__main__":
    unittest.main()
