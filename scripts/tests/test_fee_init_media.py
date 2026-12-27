"""Cold-boot real FEE against retained NOR images; never open a hardware device."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_nvm_storage import prepare_host_flash, NVM, ROOT

PAGE = 1024
HEAD = 64
BLANK = bytes([0xff]) * (2 * PAGE)


def replace(image, offset, data):
    return image[:offset] + data + image[offset + len(data):]


def stage(image, sector, count):
    """Construct a completed GC marker prefix, not a first-format retry or user record."""
    for offset in (sector * PAGE, (sector + 1) * PAGE - HEAD):
        image = replace(image, offset + 8 * count, bytes([0xff]) * (HEAD - 8 * count))
    return image


class FeeInitMedia(unittest.TestCase):
    def test_cold_boot_policy(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            prepare_host_flash(tmp)
            exe = tmp / "media.exe"
            sources = ["nvm.c", "nvm_block.c", "ufm_nvm_queue.c", "nvm_statemachine.c",
                       "fee/fee.c", "fee/fee_initialization.c"]
            subprocess.run(["gcc", "-std=gnu11", "-O0", "-Werror=implicit-function-declaration",
                            "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast",
                            "-I", str(tmp), "-I", str(ROOT / "src/include"), "-I", str(NVM), str(ROOT / "scripts/tests/nvm_storage.c"),
                            *(str(NVM / source) for source in sources), "-o", str(exe)], check=True)
            def image_from(case):
                path = tmp / (case + ".bin")
                subprocess.run([exe, case, path], check=True, timeout=5, capture_output=True)
                return path.read_bytes()

            # Two legal records at their own physical addresses, not copied pointers.
            a = image_from("refuse-submit")
            g = image_from("clean-gc")
            self.assertEqual(a[PAGE:], BLANK[PAGE:])
            self.assertEqual(g[:PAGE], BLANK[:PAGE])
            dual = a[:PAGE] + g[PAGE:]
            dirty0 = replace(BLANK, 560, b"keep")
            dirty1 = replace(BLANK, 1800, b"keep")
            bad = bytes(8)
            head_bad = replace(a, 0, bad)
            head_mid_bad = replace(a, 8, bad)
            both_bad = replace(head_bad, PAGE - HEAD, bad)
            # A true END marker, followed by an unreadable/invalid EN slot, is not a clean END.
            false_end = replace(replace(a, 24, bad), PAGE - HEAD + 24, bad)
            # Match one record from each physically distinct sector (separate native index addresses).
            first_g = bytearray(a)
            first_g[64:88] = g[g.rfind(b"G" * 16):g.rfind(b"G" * 16) + 24]
            same_key = bytes(first_g[:PAGE]) + g[PAGE:]
            two_records = image_from("write-ok")
            prefix = replace(BLANK, PAGE - HEAD, a[PAGE - HEAD:PAGE - HEAD + 8])
            dirty_prefix = replace(prefix, 120, b"keep")
            reversed_prefix = replace(BLANK, 0, a[:8])
            wrong_mark = replace(replace(a, 32, b"bad!"), PAGE - HEAD + 32, b"bad!")
            broken_pair = replace(replace(a, 4, b"bad!"), PAGE - HEAD + 4, b"bad!")
            end_corrupt_crc = replace(stage(g, 1, 3), g.rfind(b"G" * 16) + 16, b"!")
            # Preserve A/B/C and the later, intact C index. Only B's address is inconsistent.
            after_c = tmp / "abc.bin"
            subprocess.run([exe, "index-ok", tmp / "ab.bin", after_c], check=True, timeout=5, capture_output=True)
            abc = after_c.read_bytes()
            self.assertEqual(abc[112:128], b"C" * 16)
            def index_crc(data):
                c = 0xff
                for byte in data:
                    c ^= byte
                    for _ in range(8):
                        c = ((c << 1) ^ (0x1d if c & 0x80 else 0)) & 0xff
                return c ^ 0xff
            def corrupt_address(address):
                index = bytearray(abc[928:944])
                index[8:12] = address.to_bytes(4, "little")
                index[12] = index_crc(index[:12])
                return replace(abc, 928, index)
            cases = [
                ("clean-first-format", BLANK, "ok", "FORMAT"),
                ("exact-first-prefix", prefix, "ok", "RETRY"),
                ("prefix-with-orphan", dirty_prefix, "ok", "ERROR"),
                ("primary-first-is-not-retry", reversed_prefix, "ok", "ERROR"),
                ("both-padding-unknown", wrong_mark, "ok", "ERROR"),
                ("one-subword-in-each-header", broken_pair, "ok", "A"),
                ("end-value-crc-damaged", end_corrupt_crc, "ok", "BADCRC"),
                ("normal-a", a, "ok", "A"), ("gc-g", g, "ok", "G"),
                ("dirty-first-body", dirty0, "ok", "ERROR"), ("dirty-peer-body", dirty1, "ok", "ERROR"),
                ("primary-readable-bad", head_bad, "ok", "A"),
                ("primary-middle-invalid", head_mid_bad, "ok", "A"),
                ("primary-blank-backup-active", replace(a, 0, BLANK[:HEAD]), "ok", "A"),
                ("two-bad-headers", both_bad, "ok", "ERROR"),
                ("two-active-no-generation", dual, "ok", "ERROR"),
                ("active-and-unknown-peer", replace(a, PAGE + 400, b"keep"), "ok", "ERROR"),
                ("active-and-copy-ended", stage(dual, 1, 3), "ok", "DENY"),
                ("unique-ended-recovery", stage(g, 1, 3), "ok", "G"),
                ("same-key-agreement", stage(same_key, 1, 3), "ok", "G"),
                ("same-key-double-en", same_key, "ok", "ERROR"),
                ("same-key-start", stage(same_key, 1, 2), "ok", "G"),
                ("source-latest-index-erased", stage(replace(two_records, 928, bytes([0xff]) * 16)[:PAGE] + g[PAGE:], 1, 3), "ok", "ERROR"),
                ("peer-read-conceals-second-en", dual, "peer-headers", "ERROR"),
                ("replayed-index-address", replace(abc, 928, abc[944:960]), "ok", "ERROR"),
                ("misaligned-index-address", corrupt_address(0x10010059), "ok", "ERROR"),
                ("overlap-index-address", corrupt_address(0x10010398), "ok", "ERROR"),
                ("out-of-region-index", corrupt_address(0x10010400), "ok", "ERROR"),
                ("nonblank-but-read-all-ff", abc, "read-ff-second", "ERROR"),
                ("two-ended", stage(stage(dual, 0, 3), 1, 3), "ok", "ERROR"),
                ("partial-with-data", stage(a, 0, 1), "ok", "ERROR"),
                ("bad-en-not-clean-end", false_end, "ok", "ERROR"),
                ("header-io", a, "headers", "ERROR"),
                ("blank-query-io", BLANK, "blank-check", "ERROR"),
            ]
            # Both A and newer B were acknowledged on this image; losing observation of
            # either slot denies "current", not just append. A damaged header is independent.
            for tag, image in (("healthy", two_records), ("bad-primary", replace(two_records, 0, bad))):
                for fault in ("probe-first", "probe-second", "read-first", "read-second"):
                    cases.append((f"index-io-{tag}-{fault}", image, fault, "ERROR"))
            for name, medium, fault, expected in cases:
                with self.subTest(name=name):
                    original = tmp / "input.bin"
                    saved = tmp / "output.bin"
                    original.write_bytes(medium)
                    for boot in range(2):
                        proc = subprocess.run([exe, "cold-observe", fault, original, saved],
                                              capture_output=True, text=True, check=True, timeout=5)
                        fields = proc.stdout.strip().split()
                        status, accept, erases, writes, nvm, sample, uniform = fields[:7]
                        pending, read_status, read_value, writable, after_read = map(int, fields[7:])
                        actual = (status, int(accept), int(erases), int(writes))
                        detail = f"{name} boot={boot} actual={actual} NVM={nvm} value={sample}"
                        print(detail)
                        self.assertEqual((pending, after_read), (0, 0), detail)
                        if expected in ("ERROR", "DENY"):
                            self.assertEqual((int(nvm), read_status, read_value, writable), (3, 3, 0x7e, 0), detail)
                        if expected in ("A", "G"):
                            self.assertEqual((read_status, read_value), (5, ord(expected)), detail)
                        if expected == "BADCRC":
                            self.assertEqual((int(nvm), read_status, read_value, writable), (4, 3, 0x7e, 0), detail)
                        if name not in ("clean-first-format", "exact-first-prefix", "normal-a", "gc-g"):
                            self.assertEqual(writable, 0, detail)
                        if expected == "RETRY" and boot == 0:
                            self.assertEqual(actual, ("IDLE", 1, 1, 16), detail)
                            self.assertEqual(saved.read_bytes()[PAGE:], BLANK[PAGE:], detail)
                            self.assertEqual(saved.read_bytes()[HEAD:PAGE - HEAD], BLANK[HEAD:PAGE - HEAD], detail)
                        elif expected == "FORMAT" and boot == 0:
                            self.assertEqual(actual[:3], ("IDLE", 1, 0), detail)
                            self.assertGreater(int(writes), 0, detail)
                        else:
                            state = ("ERROR", 0) if expected == "ERROR" else ("IDLE", 1)
                            self.assertEqual(actual, (*state, 0, 0), detail)
                            self.assertEqual(saved.read_bytes(), original.read_bytes(), detail)
                            if expected in ("A", "G"):
                                self.assertEqual((int(nvm), int(sample), int(uniform)),
                                                 (5, ord(expected), 1), detail)
                        original.write_bytes(saved.read_bytes())
                    if name.startswith("index-io-"):
                        # Clear only the model's transient fault by starting another process.
                        # B is still on the exact original medium; neither failed boot wrote it.
                        self.assertEqual(original.read_bytes(), medium)
                        subprocess.run([exe, "restart", original, "B"], check=True, timeout=5)
                    if name == "nonblank-but-read-all-ff":
                        subprocess.run([exe, "restart", original, "C"], check=True, timeout=5)


if __name__ == "__main__":
    unittest.main()
