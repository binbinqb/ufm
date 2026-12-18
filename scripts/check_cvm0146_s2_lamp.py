"""EVB only: verify a real S2 hold/release while CAN requests red OFF."""
import argparse
import ctypes as ct
import time

import serial

from check_cvm0146_rte import check, command, read_frame, require


STEPS = [(0, "initial off"), (1, "physical press"), (0, "physical release")]


def observe(lib, handles, port, timeout):
    off_request = bytes.fromhex("40 07 F4 01 FA 00 00 00")
    button = red = duty = None
    step = 0
    command(port, "CANIF tx 1")
    start = next_cmd = next_hb = time.monotonic()
    print("READY: release S2, then hold it for two seconds and release.", flush=True)
    try:
        while time.monotonic() - start < timeout:
            now = time.monotonic()
            if now >= next_hb:
                check(lib.canWriteWait(handles[1], 0x251, b"\x10", 1, 2, 200))
                next_hb += .1
            if now >= next_cmd:
                check(lib.canWriteWait(handles[0], 0x100, off_request, len(off_request), 2, 200))
                next_cmd += .05
            for channel, handle in enumerate(handles):
                while (frame := read_frame(lib, handle)) is not None:
                    ident, data, _ = frame
                    if channel == 1 and ident == 0x200 and len(data) == 2:
                        button = data[0] & 1
                    elif channel == 0 and ident == 0x180 and len(data) == 8:
                        red, duty = data[0] & 3, data[2]
            expected, label = STEPS[step]
            if (button, red, duty) == (expected, expected, 100 * expected):
                pin = command(port, "GPIO LED_R").split("<+")[-1][:1]
                if pin == str(expected):
                    print(f"{label}: CAN1 S2={button}, GPIO LED_R={pin}, CAN0 red={red}, duty={duty}%",
                          flush=True)
                    step += 1
                    if step == len(STEPS):
                        print("PASS: physical S2 override and release", flush=True)
                        return
            time.sleep(.003)
        raise TimeoutError(f"No completed S2 sequence; last check: {STEPS[step][1]}")
    finally:
        command(port, "CANIF tx 0")


def main(timeout):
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
            observe(lib, handles, port, timeout)
    finally:
        for h in handles:
            lib.canBusOff(h)
            lib.canClose(h)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--timeout", type=float, default=75)
    main(parser.parse_args().timeout)
