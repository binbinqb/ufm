"""CVM0146 EVB RTE normal-traffic test. Kvaser Hybrid CH1/2, COM4, 500 kbit/s."""
import argparse
import ctypes as ct
from pathlib import Path
import re
import time

import cantools
import serial

from check_cvm0146_dbc import check, command


def require(ok, detail):
    if not ok:
        raise RuntimeError(detail)


def read_frame(lib, handle):
    ident, size, flags, stamp = ct.c_long(), ct.c_uint(), ct.c_uint(), ct.c_ulong()
    buf = ct.create_string_buffer(64)
    rc = lib.canRead(handle, ct.byref(ident), buf, ct.byref(size),
                     ct.byref(flags), ct.byref(stamp))
    if rc == -2:
        return None
    check(rc)
    require(not flags.value & 0x20, "CAN error frame")
    return ident.value, buf.raw[:size.value], stamp.value


def run(lib, handles, port):
    root = Path(__file__).resolve().parents[1] / "src/tasks/cvm0146_evb/config"
    db = [cantools.database.load_file(root / f"cvm0146_evb_can{i}.dbc") for i in range(2)]
    cmd = db[0].get_message_by_name("EvbActuatorCmd")
    hb = db[1].get_message_by_name("TesterHeartbeat")
    received = {}
    seq = alive = 0
    last_tx = {}

    def send(index, msg, values):
        data = msg.encode(values)
        check(lib.canWriteWait(handles[index], msg.frame_id, data, len(data), 2, 200))
        last_tx[index] = time.monotonic()

    def phase(duration, mask, authority=True, master=True, blink=False):
        nonlocal seq, alive
        start = time.monotonic()
        next_cmd = next_hb = start
        states = []
        while time.monotonic() - start < duration:
            now = time.monotonic()
            if authority is not None and now >= next_hb:
                send(1, hb, dict(Authority=int(authority), AliveCounter=alive % 16, TestMode=0))
                alive += 1
                next_hb += .2
            if mask is not None and now >= next_cmd:
                values = {f"Load{i}Request": (mask >> i) & 1 for i in range(3)}
                if blink:
                    values["Load0Request"] = 2
                send(0, cmd, dict(values, OutputsEnabled=int(master), CmdCounter=seq % 256,
                                 BlinkPeriodMs=500, BlinkOnMs=250, CmdChecksum=0, ControlMode=0))
                next_cmd += .05
                seq += 1
            for i, h in enumerate(handles):
                while (frame := read_frame(lib, h)) is not None:
                    ident, data, stamp = frame
                    if ident not in ((0x180, 0x181) if not i else (0x210, 0x250)):
                        continue
                    decoded = db[i].decode_message(ident, data, decode_choices=False)
                    received.setdefault(ident, []).append((stamp, decoded))
                    if ident == 0x180:
                        bits = [decoded[f"Load{n}State"] for n in range(3)]
                        require(all(x in (0, 1) for x in bits), decoded)
                        require([decoded[f"Load{n}DutyPct"] for n in range(3)] == [100*x for x in bits], decoded)
                        states.append((time.monotonic(), sum(x << n for n, x in enumerate(bits))))
            time.sleep(.001)
        require(states, "No CAN0 state")
        return states

    print(command(port, "CANIF tx 1"))
    for mask in (0, 1, 2, 4, 7):
        states = phase(.135, mask)
        pins = [command(port, "GPIO LED_" + c).split("<+")[-1][0] for c in "RGB"]
        print("request", mask, "CAN0", states[-1][1], "GPIO", pins)
        require(states[-1][1] == mask and pins == [str(mask >> i & 1) for i in range(3)], states)
    # Serial GPIO queries can leave multiple state reports queued. Bound the
    # transition by time, not a fixed number of frames drained by the host.
    start = time.monotonic()
    blinking = phase(.85, 0, blink=True)
    samples = [v for t, v in blinking if t - start >= .050]
    toggles = sum(a != b for a, b in zip(samples, samples[1:]))
    require(set(samples) == {0, 1} and toggles >= 2, ("blink", blinking))
    print("LED_R blink transitions", toggles)
    require(phase(.12, 7, master=False)[-1][1] == 0, "master disabled")
    require(phase(.12, 7, False)[-1][1] == 0, "authority revoked")
    for bus, timeout in enumerate((.2, .6)):
        require(phase(.12, 7)[-1][1] == 7, "re-enable failed")
        states = phase(timeout+.08, None if bus == 0 else 7, True if bus == 0 else None)
        elapsed = next(t for t, value in states if not value) - last_tx[bus]
        print(f"CAN{bus} timeout to first OFF frame {elapsed*1000:.1f} ms")
        require(timeout-.025 <= elapsed < timeout+.055 and states[-1][1] == 0, states)
    phase(.15, 0, False, False)
    require(received[0x181][-1][1]["CurrentValidity"] == 2, "no sensor")
    require(received[0x250][-1][1]["ComReady"] == 1, "heartbeat")
    analog = received[0x210][-1][1]
    require(analog["AnalogValid"] == 1, analog)
    for name, field, scale, tolerance in [("AN_POT_1","Pot1Permille",200,8),
                                          ("AN_POT_2","Pot2Permille",200,8),
                                          ("I_AN_VBAT","BatteryVoltage",1,.15)]:
        reply = command(port, "ADC " + name)
        volts = float(re.search(r"'value':([0-9.]+)", reply)[1])
        print(field, analog[field], "ADC", volts, "V")
        require(abs(volts*scale - analog[field]) < tolerance, reply)
    for ident in (0x180, 0x210):
        samples = received[ident]
        avg = (samples[-1][0] - samples[0][0]) / (len(samples)-1)
        print(hex(ident), len(samples), f"average {avg:.2f} ms")
        require(abs(avg - (20 if ident == 0x180 else 100)) < 2, avg)
    stats = command(port, "CANIF")
    print(stats)
    require("flush_errors=0" in stats and stats.count("drop=0/0 off=0") == 2, stats)

    require(phase(.12, 7)[-1][1] == 7, "RX test setup")
    try:
        require("CAN0 DBC RX=0" in command(port, "CANIF rx 0 0"), "could not disable DBC RX")
        require(phase(.12, 7)[-1][1] == 0, "disabled DBC RX reactivated outputs")

        # Read/write of the DBC RX gate must leave the same channel's public
        # diagnostic session query unaffected.
        request = bytes((2, 0x10, 1, 0, 0, 0, 0, 0))
        check(lib.canWriteWait(handles[0], 0x7e0, request, len(request), 2, 200))
        deadline = time.monotonic() + .4
        response = None
        while time.monotonic() < deadline:
            frame = read_frame(lib, handles[0])
            if frame is not None and frame[0] == 0x7e8:
                response = frame[1]
                break
            time.sleep(.001)
        require(response is not None and response[1:3] == bytes((0x50, 1)),
                ("UDS while DBC RX disabled", response))

        require("CAN0 DBC RX=1" in command(port, "CANIF rx 0 1"), "could not re-enable DBC RX")
        require(phase(.12, None)[-1][1] == 0, "old DBC command restored after re-enable")
        require(phase(.12, 1)[-1][1] == 1, "fresh DBC command did not restore output")
        print("CAN0 DBC RX gate: disabled, UDS still responds, fresh request restores LED")
    finally:
        command(port, "CANIF rx 0 1")
        phase(.15, 0, False, False)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-evb", action="store_true",
                        help="send test CAN traffic on an isolated EVB bench")
    args = parser.parse_args(argv)
    if not args.run_evb:
        parser.error("test traffic requires --run-evb on an isolated EVB bench")

    lib = ct.windll.canlib32
    lib.canInitializeLibrary()
    channels = []
    try:
        with serial.Serial("COM4", 115200, timeout=1) as console:
            for i in range(2):
                name = ct.create_string_buffer(128)
                check(lib.canGetChannelData(i, 13, name, 128))
                require(b"Kvaser Hybrid" in name.value, name.value)
                h = check(lib.canOpenChannel(i, 0))
                channels.append(h)
                check(lib.canSetBusParams(h, -2, 0, 0, 0, 0, 0))
                check(lib.canSetBusOutputControl(h, 4))
                check(lib.canBusOn(h))
            try:
                run(lib, channels, console)
            finally:
                command(console, "CANIF tx 0")
                time.sleep(.1)
    finally:
        for h in channels:
            lib.canBusOff(h)
            lib.canClose(h)
    print("PASS")


if __name__ == "__main__":
    main()
