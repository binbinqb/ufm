"""CVM0146 bench only: Kvaser channels 0/1 to CAN0/1, 500 kbit/s, COM4."""
import argparse
import ctypes as ct
from pathlib import Path
import re
import time

import cantools
import serial


def check(rc):
    if rc < 0:
        raise RuntimeError(f"CANlib status {rc}")
    return rc


def command(port, text):
    port.write((text + "\r").encode())
    raw = port.read_until(b"CVM0146# ")
    if not raw.endswith(b"CVM0146# "):
        raise TimeoutError(raw)
    return re.sub(rb"\x1b(?:c|\[[0-9;]*[A-Za-z])", b"", raw).decode()


def receive(lib, handle, expected_id):
    ident, length, flags, stamp = ct.c_long(), ct.c_uint(), ct.c_uint(), ct.c_ulong()
    buf = ct.create_string_buffer(64)
    check(lib.canReadWait(handle, ct.byref(ident), buf, ct.byref(length),
                          ct.byref(flags), ct.byref(stamp), 500))
    if ident.value != expected_id or not flags.value & 2 or flags.value & (1 | 4 | 32):
        raise ValueError((ident.value, flags.value))
    return buf.raw[:length.value]


def run(lib, handles, port):
    dbc = Path(__file__).resolve().parents[1] / "src/mid/dbc/dbc_example.dbc"
    db = cantools.database.load_file(dbc)
    req = db.get_message_by_name("BenchRequest")
    reply = db.get_message_by_name("BenchReply")
    cases = [
        (12.375, -12.75, 13, 1, 0x1234),
        (48.5, 65.25, 2, 0, 0xABCD),
        (0, -100, 0, 0, 0),
        (100, 200, 15, 1, 65535),
    ]
    for offset in range(len(cases)):
        expected = []
        for channel, handle in enumerate(handles):
            case = cases[(channel + offset) % len(cases)]
            signals = dict(zip(("Voltage", "Temperature", "Counter", "Enabled", "Tag"), case))
            data = req.encode(signals)
            check(lib.canWriteWait(handle, req.frame_id, data, len(data), 2, 300))
            expected.append(dict(signals, Bus=channel))
        time.sleep(0.02)
        for channel, handle in enumerate(handles):
            response = command(port, f"CANIF send {channel}")
            if "queued" not in response:
                raise ValueError(response)
            actual = receive(lib, handle, reply.frame_id)
            if actual != reply.encode(expected[channel]) or reply.decode(actual) != expected[channel]:
                raise ValueError((channel, actual.hex(), expected[channel]))
            print(f"CAN{channel} {actual.hex()} {reply.decode(actual)}")

    time.sleep(1.1)
    before = command(port, "CANIF")
    for handle in handles:
        for data in (b"\x00" * 7, b"\xff" * 8):
            check(lib.canWriteWait(handle, req.frame_id, data, len(data), 2, 300))
    time.sleep(0.02)
    after = command(port, "CANIF")
    def stats(text):
        return re.findall(r"dbc=(\d+) timeout=(\d+) invalid=(\d+)", text)
    old, new = stats(before), stats(after)
    if len(old) != 2 or new != [(count, "1", str(int(bad)+2)) for count, _, bad in old]:
        raise ValueError((before, after))
    check(lib.canWriteWait(handles[0], 0x7E0, bytes.fromhex("02 3e 00"), 3, 2, 300))
    if receive(lib, handles[0], 0x7E8)[:3] != bytes.fromhex("02 7e 00"):
        raise ValueError("TesterPresent failed")
    print("PASS: 8 DBC round trips, 4 invalid frames, timeout and CAN0 UDS")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM4")
    args = parser.parse_args()
    canlib = ct.windll.canlib32
    canlib.canInitializeLibrary()
    channels = []
    try:
        with serial.Serial(args.port, 115200, timeout=1) as console:
            for index in (0, 1):
                h = check(canlib.canOpenChannel(index, 0))
                channels.append(h)
                check(canlib.canSetBusParams(h, -2, 0, 0, 0, 0, 0))
                check(canlib.canSetBusOutputControl(h, 4))
                check(canlib.canBusOn(h))
            run(canlib, channels, console)
    finally:
        for h in channels:
            canlib.canBusOff(h)
            canlib.canClose(h)
