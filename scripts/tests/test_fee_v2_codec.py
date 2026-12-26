"""Compile the actual private FEE2 C codec and compare to the byte model."""
from copy import deepcopy
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

import test_fee_v2_media_model as model

ROOT = Path(__file__).resolve().parents[2]
FEE = ROOT / "src/mid/nvm/fee/v2"
ABSENT = 255
NO_FAULT = (255, 255)
GOLDEN_HEADER = bytes.fromhex(
    "46 45 45 32 02 02 01 00 01 00 00 02 9B 74 C0 D4 "
    "03 00 00 00 00 00 00 00 02 00 00 00 00 00 00 00 "
    "01 00 00 00 00 00 00 00 44 09 B3 FE 50 52 45 32 "
    "01 00 02 00 8B C3 8B 02 08 3B 64 05 53 45 41 32")
GOLDEN_RECORD = bytes.fromhex("10 00 11 00 40 00 01 00 5B C4 CA 9D 52 45 43 32")


def image_wire(media, faults):
    result = b"".join(bytes(page) for page in media.pages)
    result += bytes(int(offset in used) for used in media.used
                    for offset in range(0, model.PAGE, 8))
    unknown = sum(1 << zone for zone in media.unreadable)
    return result + bytes((unknown, *faults))


def zone_id(scan):
    return ABSENT if scan is None else scan.ident.zone


class FeeV2Codec(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.tmp = Path(cls.temp.name)
        cls.exe = cls.tmp / "fee_v2_codec.exe"
        cls.compiler = ["gcc", "-std=c99", "-pedantic", "-Wall", "-Wextra", "-Werror", "-O0"]
        cls.sources = [ROOT / "scripts/tests/fee_v2_codec.c", FEE / "fee_v2_format.c", FEE / "fee_v2_scan.c"]
        subprocess.run([*cls.compiler, "-I", str(FEE), *map(str, cls.sources), "-o", str(cls.exe)],
                       cwd=cls.tmp, capture_output=False, check=True)
        cls.sanitized = None
        # Some Windows GCC distributions have no sanitizer runtime. Check
        # toolchain capability independently before using it on the actual code.
        probe = cls.tmp / "sanitizer_probe.c"
        probe.write_text("int main(void) { return 0; }\n", encoding="ascii")
        san_probe = cls.tmp / "sanitizer_probe.exe"
        san_flags = ["-fsanitize=undefined", "-fno-sanitize-recover=all"]
        proc = subprocess.run([*cls.compiler, *san_flags, str(probe), "-o", str(san_probe)],
                              cwd=cls.tmp, capture_output=True)
        if proc.returncode == 0 and subprocess.run([str(san_probe)], cwd=cls.tmp, capture_output=True).returncode == 0:
            cls.sanitized = cls.tmp / "fee_v2_codec_ubsan.exe"
            subprocess.run([*cls.compiler, *san_flags, "-I", str(FEE), *map(str, cls.sources),
                            "-o", str(cls.sanitized)], cwd=cls.tmp, check=True)
            print("FEE2 GCC strict C99 + UBSan enabled")
        else:
            print("FEE2 GCC strict C99; UBSan runtime unavailable")

    def run_harness(self, *args):
        def execute(exe):
            proc = subprocess.run([str(exe), *map(str, args)], cwd=self.tmp,
                                  capture_output=True, text=True, timeout=120)
            self.assertEqual(proc.returncode, 0, (args, proc.stdout[-1000:], proc.stderr))
            return proc.stdout
        result = execute(self.exe)
        if self.sanitized is not None:
            self.assertEqual(execute(self.sanitized), result)
        return result

    def batch(self, cfg, rows):
        rows = list(rows)
        fixture = self.tmp / "fee_v2_images.bin"
        head = struct.pack("<IH", cfg.layout, len(cfg.lengths))
        head += b"".join(struct.pack("<HH", k, length) for k, length in cfg.lengths)
        fixture.write_bytes(head + b"".join(image_wire(media, faults) for _, media, faults in rows))
        output = self.run_harness("batch", fixture)
        lines = output.splitlines()
        self.assertEqual(len(lines), len(rows))
        parsed = []
        for index, line in enumerate(lines):
            tokens = line.split()
            self.assertEqual(len(tokens), 12 + len(cfg.lengths), (index, line))
            self.assertEqual(int(tokens[0]), index)
            parsed.append(dict(state=tokens[1], current=int(tokens[2]), previous=int(tokens[3]),
                               historical=int(tokens[4]), retire=int(tokens[5]), zones=tokens[6:9],
                               values={key: bytes.fromhex(token.split(":")[2])
                                       for (key, _), token in zip(cfg.lengths, tokens[9:-3]) if token != "-"},
                               refs={key: tuple(map(int,token.split(":")[:2]))
                                     for (key, _), token in zip(cfg.lengths, tokens[9:-3]) if token != "-"},
                               reads=int(tokens[-3]), probes=int(tokens[-2]), faults=int(tokens[-1])))
        for row in parsed:
            self.assertGreater(row["reads"] + row["probes"], 0)
        return parsed

    def compare_rows(self, cfg, rows):
        rows = list(rows)
        actual = self.batch(cfg, rows)
        for (label, media, faults), c in zip(rows, actual):
            with self.subTest(label=label):
                self.assertEqual(faults, NO_FAULT)
                expected = model.mount(cfg, media.raw(), media.physically_blank)
                self.assertEqual(c["state"], expected.state)
                self.assertEqual(c["current"], zone_id(expected.current))
                self.assertEqual(c["previous"], zone_id(expected.previous))
                self.assertEqual(c["historical"], zone_id(expected.historical))
                self.assertEqual(c["retire"], zone_id(expected.retire))
                values = {} if expected.current is None else expected.current.latest
                self.assertEqual(c["values"], values)
                zones=[model.scan_page(cfg,i,raw,media.physically_blank).state
                       for i,raw in enumerate(media.raw())]
                self.assertEqual(c["zones"],zones)
                refs={}
                if expected.current is not None:
                    # The independent model already authorized this exact
                    # contiguous prefix. Read its wire descriptor references,
                    # not the C implementation's derived latest map.
                    raw=media.raw()[expected.current.ident.zone]
                    for i in range(expected.current.entries):
                        slot=model.FIRST_SLOT-16*i
                        key,_,offset,_=struct.unpack_from("<HHHH",raw,slot)
                        refs[key]=(offset,slot)
                self.assertEqual(c["refs"],refs)
        return actual

    def test_01_golden_wire_and_decoder(self):
        lines = self.run_harness("golden").splitlines()
        output = dict(item.split("=") for item in lines[0].split())
        self.assertEqual(output["cfg"], "d4c0749b")
        self.assertEqual(output["digest"], "028bc38b")
        self.assertEqual(bytes.fromhex(output["header"]), GOLDEN_HEADER)
        self.assertEqual(bytes.fromhex(output["record"]), GOLDEN_RECORD)
        self.assertIn("header_mutations=64 record_encoder_rejects=7", lines[1])

    def test_02_config_and_callback_preflight(self):
        self.assertIn("config_rejects=10 invalid_api_rejects=6 callbacks=0", self.run_harness("config"))

    def test_03_all_virgin_append_gc_images(self):
        cfg = model.CFG
        virgin = model.Medium()
        plan = model.virgin_plan(cfg, virgin.raw(), virgin.physically_blank)
        initial = [(f"init:{name}", image, NO_FAULT)
                   for name, image in model.all_cuts(cfg, virgin, plan)]
        self.compare_rows(cfg, initial)

        append = []
        for key, value in ((1, model.VALUES[1]), (2, model.VALUES[2]), (3, b"123456789")):
            media = model.initialized()
            plan = model.live_append_plan(cfg, media.raw(), key, value, media.physically_blank)
            append.extend((f"append:{key}:{name}", image, NO_FAULT)
                          for name, image in model.all_cuts(cfg, media, plan))
        self.compare_rows(cfg, append)
        old = model.with_values()
        plan = model.rotate_plan(cfg, old.raw(), old.physically_blank)
        gc = [(f"gc:{name}", image, NO_FAULT) for name, image in model.all_cuts(cfg, old, plan)]
        self.compare_rows(cfg, gc)
        print(f"FEE2 differential: virgin/init {len(initial)}, append {len(append)}, GC {len(gc)} rows")

    def test_04_corrupted_media_and_duplicate_lineage(self):
        cfg = model.CFG
        medium = model.with_values()
        cases = []
        # Corruption in either complete mirrored header must never be hidden.
        for zone in (0, 1):
            for start in (0, model.TAIL):
                for i in range(64):
                    cases.append((f"header:{zone}:{start+i}",
                                  model.mutate(medium, zone, start+i, 1), NO_FAULT))
        # First and second descriptors/commits, plus non-FF logical bytes.
        for offset in range(model.FIRST_SLOT-16, model.FIRST_SLOT+16):
            cases.append((f"record:{offset}", model.mutate(medium, 1, offset, 1), NO_FAULT))
        for offset in range(model.HEADER+8, model.HEADER+16):
            cases.append((f"payload:{offset}", model.mutate(medium, 1, offset, 1), NO_FAULT))
        dup = model.Medium()
        dup = model.install(cfg, dup, model.Identity(0, 1), {})
        dup = model.install(cfg, dup, model.Identity(1, 1), {})
        cases.append(("duplicate-generation", dup, NO_FAULT))
        mismatch = model.install(cfg, medium, model.Identity(2, 3, 1, 2, 0, 1),
                                 {1: b"abc", 2: model.VALUES[2]})
        cases.append(("checkpoint-mismatch", mismatch, NO_FAULT))
        wrong = model.install(cfg, medium, model.Identity(2, 3, 0, 2, 1, 1), model.VALUES)
        cases.append(("wrong-parent", wrong, NO_FAULT))
        rotated, _ = model.prefix(cfg, medium, model.rotate_plan(cfg, medium.raw(), medium.physically_blank),
                                  len(model.rotate_plan(cfg, medium.raw(), medium.physically_blank)))
        plan = model.rotate_plan(cfg, rotated.raw(), rotated.physically_blank)
        rotated, _ = model.prefix(cfg, rotated, plan, len(plan))
        retired = model.mount(cfg, rotated.raw(), rotated.physically_blank).current.ident.retire
        unknown = deepcopy(rotated)
        unknown.unreadable.add(retired)
        cases.append(("unknown-retired", unknown, NO_FAULT))
        self.compare_rows(cfg, cases)
        print(f"FEE2 corrupted byte/lineage differential: {len(cases)} rows")

    def test_05_independent_physical_blank_and_error_injection(self):
        cfg = model.CFG
        medium = model.initialized()
        occupied = deepcopy(medium)
        occupied.program(2, 0, b"12345678", "prefix0")
        self.assertEqual(medium.raw(), occupied.raw())
        source = deepcopy(medium)
        source.program(1, model.HEADER, b"12345678", "prefix0")
        self.assertEqual(medium.raw(), source.raw())
        plan = model.rotate_plan(cfg, medium.raw(), medium.physically_blank)
        prepared, _ = model.prefix(cfg, medium, plan, 12)
        consumed_seal = deepcopy(prepared)
        consumed_seal.program(2, 56, b"12345678", "prefix0")
        rows = [("baseline", medium, NO_FAULT), ("occupied spare", occupied, NO_FAULT),
                ("occupied data", source, NO_FAULT), ("prepared", prepared, NO_FAULT),
                ("consumed seal", consumed_seal, NO_FAULT)]
        self.compare_rows(cfg, rows)
        with_data = model.with_values()
        injected = [("current read failure", medium, (1, 255)),
                    ("spare probe failure", medium, (255, 2)),
                    ("active gap-only probe failure", medium, (255, 0x41)),
                    ("active invalid probe enum", medium, (255, 0x81)),
                    ("latest payload-only read failure", with_data, (0x41, 255))]
        for (label, _, _), result in zip(injected, self.batch(cfg, injected)):
            with self.subTest(label=label):
                self.assertEqual(result["current"], ABSENT)
                self.assertEqual(result["values"], {})
                self.assertGreater(result["faults"], 0)
        print("FEE2 independent physical oracle/read/probe failures: 10 rows")

    def test_06_bounds_hidden_slot_genesis_and_capacity(self):
        # 22 individually valid 40-byte records consume 880 B, exceeding the
        # physical 864-B invariant although config's live set is admissible.
        cfg = model.Config(((1, 17),))
        m = model.initialized(cfg)
        ident = model.Identity(1, 2, 0, 1)
        for i in range(22):
            offset = model.HEADER + 24*i
            slot = model.FIRST_SLOT - 16*i
            value = bytes((i,)) * 17
            desc = struct.pack("<HHHH", 1, len(value), offset, 1)
            for pos in range(0, 24, 8):
                m.program(1, offset+pos, (value+b"\xff"*7)[pos:pos+8])
            m.program(1, slot, desc)
            m.program(1, slot+8, model.record_commit(cfg, ident, slot, desc, value))
        row = self.batch(cfg, [("overflow physical replay", m, NO_FAULT)])[0]
        self.assertEqual(row["current"], ABSENT)
        self.assertEqual(row["zones"][1], "unknown")

        # A later valid fixed-slot commit inside a large alleged orphan
        # cannot be ignored just because its physical bytes resemble payload.
        cfg = model.Config(((1, 256), (2, 8)))
        m = model.initialized(cfg)
        for _ in range(20):
            plan = model.live_append_plan(cfg, m.raw(), 2, b"abcdefgh", m.physically_blank)
            m, _ = model.prefix(cfg, m, plan, len(plan))
        current = model.mount(cfg, m.raw(), m.physically_blank).current
        slot = model.FIRST_SLOT - 16*current.entries
        m.program(1, slot, struct.pack("<HHHH", 1, 256, current.data_end, 1))
        m.program(1, current.data_end, b"abcdefgh")
        later = 464
        desc = struct.pack("<HHHH", 2, 8, current.data_end, 1)
        m.program(1, later, desc)
        m.program(1, later+8, model.record_commit(cfg, ident, later, desc, b"abcdefgh"))
        self.compare_rows(cfg, [("hidden later REC2", m, NO_FAULT)])

        cfg = model.CFG
        m = model.initialized()
        plan = model.records_plan(cfg, model.Identity(0, 1), [(2, model.VALUES[2])])
        m, _ = model.prefix(cfg, m, plan, len(plan))
        row = self.batch(cfg, [("genesis cannot append", m, NO_FAULT)])[0]
        self.assertEqual(row["current"], ABSENT)
        self.assertEqual(row["zones"][0], "unknown")

        cfg = model.Config(((1, 416),))
        m = model.initialized(cfg)
        for value in (b"A"*416, b"B"*416):
            plan = model.live_append_plan(cfg, m.raw(), 1, value, m.physically_blank)
            m, _ = model.prefix(cfg, m, plan, len(plan))
        self.compare_rows(cfg, [("exact capacity", m, NO_FAULT)])
        print("FEE2 capacity/replay/hidden-slot/genesis: 4 rows")


if __name__ == "__main__":
    unittest.main(verbosity=2)
