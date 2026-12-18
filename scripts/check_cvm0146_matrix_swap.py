"""Exercise the EVB load0 loop with literal wire bytes at 500 kbit/s."""
import argparse
import ctypes as ct
from pathlib import Path
import sys
import time

import serial

from check_cvm0146_rte import check, command, read_frame, require

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/can_dbc_tools/tests"))
from evb_matrix_fixture import COMMAND, HEARTBEAT, HEARTBEAT_ID


def run(lib, handles, port, profile):
    command_id, cases = COMMAND[profile]
    other_id, other_cases = next(record for name, record in COMMAND.items() if name != profile)

    def phase(duration, expected, frame_id=None, data=None):
        start = next_cmd = next_heartbeat = time.monotonic()
        samples = []
        while time.monotonic() - start < duration:
            now = time.monotonic()
            if now >= next_heartbeat:
                check(lib.canWriteWait(handles[1], HEARTBEAT_ID, HEARTBEAT, len(HEARTBEAT), 2, 200))
                next_heartbeat += .1
            if frame_id is not None and now >= next_cmd:
                check(lib.canWriteWait(handles[0], frame_id, data, len(data), 2, 200))
                next_cmd += .04
            for ch, h in enumerate(handles):
                while (frame := read_frame(lib, h)) is not None:
                    received_id, payload, _ = frame
                    if ch == 0 and received_id == 0x180:
                        require(len(payload) == 8, payload)
                        samples.append((payload[0] & 0x3f, payload[2]))
            time.sleep(.001)
        require(samples and samples[-1] == (expected, 100 * expected),
                (profile, hex(frame_id) if frame_id is not None else "timeout", expected, samples))
        return samples[-1]

    command(port, "CANIF tx 1")
    try:
        checks = [
            ("reject other profile", .16, 0, other_id, other_cases["on"]),
            ("on", .16, 1, command_id, cases["on"]),
            ("off", .16, 0, command_id, cases["off"]),
            ("on again", .16, 1, command_id, cases["on"]),
            ("invalid", .16, 0, command_id, cases["invalid"]),
            ("on before timeout", .16, 1, command_id, cases["on"]),
            ("timeout", .30, 0, None, None),
            ("recover", .16, 1, command_id, cases["on"]),
        ]
        for label, *args in checks:
            state, duty = phase(*args)
            print(f"{profile}: {label}: load0={state}, duty={duty}%", flush=True)
        require(command(port, "GPIO LED_R").split("<+")[-1][:1] == "1", "red LED not active")
    finally:
        try:
            phase(.16, 0, command_id, cases["off"])
        finally:
            command(port, "CANIF tx 0")


def main(profile):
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
            run(lib, handles, port, profile)
    finally:
        for h in handles:
            lib.canBusOff(h)
            lib.canClose(h)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=COMMAND)
    main(parser.parse_args().profile)
