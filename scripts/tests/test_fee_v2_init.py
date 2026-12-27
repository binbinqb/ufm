"""Compare the private initializer with the independent descriptor-first model."""
from pathlib import Path
import subprocess
import tempfile
import unittest

import test_fee_v2_media_model as model
from test_fee_v2_job import FLAGS

HERE = Path(__file__).resolve().parent
V2 = HERE.parents[1] / "src/mid/nvm/fee/v2"


def generate(folder):
    cfg = model.CFG
    blank = model.Medium()
    plan = model.virgin_plan(cfg, blank.raw(), blank.physically_blank)
    writes = [a for a in plan if a.kind == "program"]
    assert len(writes) == 32
    lines = ["static const command_t expected[] = {"]
    for a in writes:
        data = ",".join(map(str, a.data))
        lines.append("{%d,%d,{%s}}," % (a.zone, a.offset, data))
    lines.append("};")
    (folder / "init_vectors.h").write_text("\n".join(lines) + "\n", encoding="ascii")

    def signature(image):
        return image.raw(), tuple(map(frozenset, image.used))

    accepted = {signature(model.prefix(cfg, blank, plan, n)[0]): start
                for n, start in [(0, 0), (16, 16), (33, 32)]}
    images = [im for _, im in model.all_cuts(cfg, blank, plan)]
    images.append(model.install(cfg, model.Medium(), model.Identity(0, 1), {1: b"abc"}))
    images.append(model.install(cfg, model.Medium(), model.Identity(1, 1), {}))
    images.append(model.with_values())
    for zone in range(3):
        im = model.initialized()
        im.used[zone].add(512)
        images.append(im)
    lost = model.initialized()
    append = model.live_append_plan(cfg, lost.raw(), 1, b"abc", lost.physically_blank)
    lost = model.prefix(cfg, lost, append, len(append))[0]
    assert 1 in model.mount(cfg, lost.raw(), lost.physically_blank).current.latest
    lost.pages[1][:] = bytes([255]) * 1024
    lost.used[1].clear()
    assert accepted[signature(lost)] == 16
    images.append(lost)
    with (folder / "cuts.bin").open("wb") as out:
        for image in images:
            out.write(bytes([accepted.get(signature(image), 255)]))
            out.write(b"".join(image.pages))
            for used in image.used:
                out.write(bytes(i in used for i in range(0, 1024, 8)))
    return len(images)


class Init(unittest.TestCase):
    def test_init(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            count = generate(folder)
            exe = folder / "init.exe"
            subprocess.run([*FLAGS, "-I", V2, "-I", folder, HERE / "fee_v2_init_test.c",
                            V2 / "fee_v2_format.c", V2 / "fee_v2_scan.c",
                            V2 / "fee_v2_init.c", "-o", exe], check=True)
            subprocess.run([exe, str(count)], cwd=folder, check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
