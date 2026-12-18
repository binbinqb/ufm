"""EVB RGB red dimmer: literal CAN commands and MFT output sampling at 500 kbit/s."""
import argparse
import ctypes as ct
import re
import time

import serial

from check_cvm0146_rte import check, command, read_frame, require


def measured_pct(port):
    result = command(port, "RGB sample")
    match = re.search(r"RGB MFT high \(permille\) (\d+) (\d+) (\d+)", result)
    require(match is not None, result)
    red, green, blue = map(int, match.groups())
    require(green == 0 and blue == 0, result)
    return red / 10.0


class Bench:
    def __init__(self, lib, handles):
        self.lib = lib
        self.handles = handles
        self.next_tx = time.monotonic()
        self.rgb = self.s3 = self.pot = None

    def tick(self, payload, authority=True):
        now = time.monotonic()
        if now >= self.next_tx:
            if payload is not None:
                check(self.lib.canWriteWait(self.handles[0], 0x110, payload, len(payload), 2, 200))
            hb = b"\x10" if authority else b"\x00"
            check(self.lib.canWriteWait(self.handles[1], 0x251, hb, len(hb), 2, 200))
            self.next_tx = now + .05
        for channel, handle in enumerate(self.handles):
            while (frame := read_frame(self.lib, handle)) is not None:
                ident, data, _ = frame
                if channel == 1 and ident == 0x201 and len(data) == 4:
                    self.rgb = ((data[0] >> 3) & 3, data[1] / 2.0, data[2], data[3])
                elif channel == 1 and ident == 0x200 and len(data) == 2:
                    self.s3 = bool(data[0] & 2)
                elif channel == 1 and ident == 0x210 and len(data) == 8:
                    self.pot = int.from_bytes(data[:2], "little")

    def phase(self, seconds, payload, authority=True):
        self.rgb = None
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.tick(payload, authority=authority)
            time.sleep(.002)
        return self.rgb


def automatic(bench, port):
    off, invalid, high = bytes(4), bytes((3, 150, 0, 0)), bytes((1, 150, 0, 0))

    def expect(label, duty, seconds, payload, authority=True):
        status = bench.phase(seconds, payload, authority=authority)
        require(status == (int(duty != 0), duty, 0, 0), (label, status))
        actual = measured_pct(port)
        require(abs(actual - duty) <= 4.0, (label, duty, actual))
        print(f"{label}: CAN {duty}%, MFT output {actual:.1f}%", flush=True)

    expect("off", 0, .18, off)
    expect("manual 25", 25, .18, bytes((1, 50, 0, 0)))
    expect("manual 75", 75, .18, high)
    expect("manual 100", 100, .18, bytes((1, 200, 0, 0)))
    expect("authority revoked", 0, .18, high, authority=False)
    expect("manual recovered", 75, .18, high)
    expect("invalid mode", 0, .18, invalid)
    expect("manual before timeout", 75, .18, high)
    expect("timeout", 0, .65, None)
    expect("manual after timeout", 25, .18, bytes((1, 50, 0, 0)))
    expect("off after test", 0, .18, off)
    print("PASS: automatic PWM and CAN feedback", flush=True)


def local(bench, port, timeout, previous=None):
    off = bytes(4)
    baseline = bench.phase(.2, off)
    require(bench.s3 is False and baseline == (0, 0, 0, 0), (bench.s3, baseline))
    print("READY: hold S3, keep POT1 still for a moment, then turn it and release S3.", flush=True)
    first = previous
    second = candidate = None
    stable_since = time.monotonic()
    deadline = stable_since + timeout
    while time.monotonic() < deadline:
        bench.tick(off)
        if bench.s3 and bench.pot is not None and bench.rgb:
            expected = (bench.pot + 5) // 10
            duty = bench.rgb[1]
            now = time.monotonic()
            if abs(duty - expected) > 1:
                candidate = None
            elif candidate != duty:
                candidate, stable_since = duty, now
            elif now - stable_since >= .18 and (first is None or (second is None and abs(duty - first) >= 12)):
                actual = measured_pct(port)
                if abs(actual - duty) <= 5.0:
                    print(f"S3 held: POT1 {bench.pot}/1000, CAN {duty:.0f}%, MFT output {actual:.1f}%",
                          flush=True)
                    if first is None:
                        first = duty
                    else:
                        second = duty
                stable_since = time.monotonic()
        elif second is not None and bench.s3 is False and bench.rgb == (0, 0, 0, 0):
            actual = measured_pct(port)
            require(actual <= 4.0, actual)
            print("PASS: physical S3, two POT1 positions and release to OFF", flush=True)
            return
        time.sleep(.003)
    raise TimeoutError(f"S3/POT1 sequence incomplete: first={first}, second={second}")


def main(interactive, timeout, previous=None):
    lib = ct.windll.canlib32
    lib.canInitializeLibrary()
    handles = []
    try:
        for i in range(2):
            name = ct.create_string_buffer(128)
            check(lib.canGetChannelData(i, 13, name, len(name)))
            require(b"Kvaser Hybrid" in name.value, name.value)
            h = check(lib.canOpenChannel(i, 0))
            handles.append(h)
            check(lib.canSetBusParams(h, -2, 0, 0, 0, 0, 0))
            check(lib.canSetBusOutputControl(h, 4))
            check(lib.canBusOn(h))
        with serial.Serial("COM4", 115200, timeout=1) as port:
            bench = Bench(lib, handles)
            command(port, "CANIF tx 1")
            try:
                if interactive:
                    local(bench, port, timeout, previous)
                else:
                    automatic(bench, port)
            finally:
                bench.phase(.15, bytes(4), authority=False)
                command(port, "CANIF tx 0")
    finally:
        for h in handles:
            lib.canBusOff(h)
            lib.canClose(h)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--local", action="store_true")
    parser.add_argument("--timeout", type=float, default=100)
    parser.add_argument("--previous", type=float, help="Duty already observed in a prior hold, in percent")
    args = parser.parse_args()
    if args.previous is not None and (not args.local or not 0 <= args.previous <= 100):
        parser.error("--previous requires --local and a duty between 0 and 100")
    main(args.local, args.timeout, args.previous)
