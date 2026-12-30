"""Offline unit and real virtual-CAN library-chain checks; author: binbina."""

import argparse
from pathlib import Path
import struct
from threading import Event
import unittest
import zlib

from boot_protocol import Cancelled, Timing, session
from firmware_image import FirmwareImage, CAPACITY
from simulation import SimulatedEcu, virtual_peer

FAST = Timing(first=0.5, pending=0.3, overall=1.5, frame=0.25, send=1.0)


def app_bytes(length: int = 0x403) -> bytes:
    data = bytearray(length)
    struct.pack_into("<II", data, 0, 0x2000F000, 0x10401)
    data[0x401] = 0xbf
    return bytes(data)


def image() -> FirmwareImage:
    return FirmwareImage.from_binary(app_bytes())


def record(kind: int, address: int, data: bytes) -> str:
    raw = struct.pack(">BHB", len(data), address, kind) + data
    return ":" + (raw + bytes([-sum(raw) & 255])).hex() + "\n"


BASE = record(4, 0, b"\x00\x01")
VECTOR = record(0, 0, app_bytes()[:8])
CODE = record(0, 0x400, b"\x00\xbf")
EOF = record(1, 0, b"")


class Images(unittest.TestCase):
    def test_crc(self):
        self.assertEqual(zlib.crc32(b"123456789"), 0xCBF43926)
        self.assertEqual(len(image().data), 0x408)
        self.assertEqual(image().data[-1], 255)

    def test_bad_vectors(self):
        for msp, pc in [(0x2000F004, 0x10401), (0x2000F000, 0x401),
                        (0x2000F000, 0x10400), (0x2000F000, 0x10403)]:
            with self.subTest(msp=msp, pc=pc):
                data = bytearray(app_bytes())
                struct.pack_into("<II", data, 0, msp, pc)
                with self.assertRaises(ValueError):
                    FirmwareImage.from_binary(bytes(data))

    def test_bounds(self):
        for data in [b"\x00" * 8, bytes(CAPACITY + 1)]:
            with self.assertRaises(ValueError):
                FirmwareImage.from_binary(data)

    def test_sparse_hex(self):
        result = FirmwareImage.from_hex(BASE + VECTOR + CODE + record(0, 0x500, b"\x33") + EOF)
        self.assertEqual(result.data[0x100], 255)
        self.assertEqual(result.data[0x500], 0x33)
        self.assertEqual(FirmwareImage.from_hex(record(2, 0, b"\x10\x00") + VECTOR + CODE + EOF),
                         FirmwareImage.from_hex(BASE + VECTOR + CODE + EOF))

    def test_checksum(self):
        with self.assertRaises(ValueError):
            FirmwareImage.from_hex(BASE + VECTOR + CODE + ":0000000100")

    def test_overlap(self):
        with self.assertRaises(ValueError):
            FirmwareImage.from_hex(BASE + VECTOR + CODE + CODE + EOF)

    def test_missing_eof(self):
        with self.assertRaises(ValueError):
            FirmwareImage.from_hex(BASE + VECTOR + CODE)

    def test_high_address(self):
        for suffix in (record(4, 0, b"\xff\xff") + VECTOR,
                       record(4, 0, b"\x00\x0e") + record(0, 0xf7ff, b"\x12\x34")):
            with self.assertRaises(ValueError):
                FirmwareImage.from_hex(BASE + VECTOR + CODE + suffix + EOF)

    def test_entry_hole(self):
        with self.assertRaises(ValueError):
            FirmwareImage.from_hex(BASE + VECTOR + record(0, 0x401, b"\xbf") + EOF)

    def test_records_after_end(self):
        with self.assertRaises(ValueError):
            FirmwareImage.from_hex(BASE + VECTOR + CODE + EOF + CODE)


class Protocol(unittest.TestCase):
    def evaluate(self, ecu, handler=None, *, cancel=None, progress=lambda _: None):
        if handler is None:
            handler = ecu.request
        if cancel is None:
            cancel = Event()
        with virtual_peer(handler) as bus, session(bus, cancel, FAST) as client:
            client.download(image(), progress)

    def test_complete(self):
        ecu = SimulatedEcu()
        history = []
        def handler(pdu):
            history.append(pdu)
            return ecu.request(pdu)
        self.evaluate(ecu, handler)
        self.assertTrue(ecu.valid)
        self.assertEqual(bytes(ecu.data), image().data)
        self.assertEqual(sum(p[0] == 0x34 for p in history), 1)
        self.assertEqual([p[1] for p in history if p[0] == 0x36], [1, 2, 3, 4, 5])

    def test_automatic_handoff(self):
        ecu = SimulatedEcu()
        ecu.running_app = True
        history = []

        def handle(pdu):
            history.append(pdu[0])
            return ecu.request(pdu)

        with virtual_peer(handle) as bus, session(bus, Event(), FAST) as client:
            client.download(image(), from_app=True)
            self.assertEqual(client.query().role, 0xA0)
        self.assertEqual(history, [0x22, 0x10, 0x22, 0x22, 0x34] + [0x36]*5 + [0x37, 0x11, 0x22])
        self.assertTrue(ecu.valid)

    def test_gate_and_role(self):
        for app in (False, True):
            ecu = SimulatedEcu()
            ecu.gate, ecu.running_app = False, app
            history = []
            def handler(pdu):
                history.append(pdu[0])
                return ecu.request(pdu)
            with self.assertRaises(ValueError):
                self.evaluate(ecu, handler)
            self.assertEqual(set(history), {0x22})

    def test_pending_timeout(self):
        ecu = SimulatedEcu()
        erases = []
        def handler(pdu):
            if pdu[0] == 0x34:
                erases.append(pdu)
                return [b"\x7f\x34\x78"]
            return ecu.request(pdu)
        with self.assertRaises(Exception):
            self.evaluate(ecu, handler)
        self.assertEqual(len(erases), 1)

    def test_bad_sequence(self):
        ecu = SimulatedEcu()
        transfers = []
        def handler(pdu):
            if pdu[0] == 0x36:
                transfers.append(pdu)
                return [b"\x76\xff"]
            if pdu[0] == 0x37:
                self.fail("unexpected CRC commit")
            return ecu.request(pdu)
        with self.assertRaises(Exception):
            self.evaluate(ecu, handler)
        self.assertEqual(len(transfers), 1)

    def test_malformed_identity(self):
        ecu = SimulatedEcu()
        with self.assertRaises(Exception):
            self.evaluate(ecu, lambda _: [b"\x62\xf1\x89"])

    def test_crc_rejected(self):
        ecu = SimulatedEcu()
        def handler(pdu):
            if pdu[0] == 0x37:
                pdu = pdu[:-1] + bytes([pdu[-1] ^ 1])
            return ecu.request(pdu)
        with self.assertRaises(Exception):
            self.evaluate(ecu, handler)
        self.assertFalse(ecu.valid)

    def test_cancel(self):
        ecu = SimulatedEcu()
        stop = Event()
        def progress(value):
            if value.accepted:
                stop.set()
        with self.assertRaises(Cancelled):
            self.evaluate(ecu, cancel=stop, progress=progress)
        self.assertEqual(len(ecu.data), 256)
        self.assertFalse(ecu.valid)

    def test_sequence_wrap(self):
        ecu = SimulatedEcu()
        large = FirmwareImage.from_binary(app_bytes(0x10200))
        sequence = []
        def handler(pdu):
            if pdu[0] == 0x36:
                sequence.append(pdu[1])
            return ecu.request(pdu)
        with virtual_peer(handler) as bus, session(bus, Event()) as client:
            client.download(large)
        self.assertEqual(sequence[254:257], [255, 0, 1])
        self.assertTrue(ecu.valid)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--image", type=Path)
    args = parser.parse_args()
    if args.image is not None:
        app = FirmwareImage.open(args.image)
        ecu = SimulatedEcu()
        with virtual_peer(ecu.request) as bus, session(bus, Event()) as client:
            client.download(app)
        assert ecu.valid and bytes(ecu.data) == app.data
        print(f"PASS APP virtual CAN: {len(app.data)} B CRC32={app.crc:08X}")
    else:
        unittest.main(argv=[__file__], verbosity=2)


if __name__ == "__main__":
    main()
