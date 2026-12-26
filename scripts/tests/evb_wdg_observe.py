"""Observe a freshly started CVM0146 EVB. Requires pyserial and python-can."""
import argparse
import re
import statistics
import time


def observe(port, bus):
    """Query status only. Never send a stop-refresh command or a CAN frame."""
    banner = port.read_all()
    if b"Welcome to CVM0146 Console" not in banner or not banner.endswith(b"CVM0146# "):
        raise RuntimeError("Expected a fresh EVB console prompt after reset")

    # Discard startup traffic before measuring the foreground loop.
    for _ in range(4096):
        if bus.recv(0) is None:
            break
    else:
        raise RuntimeError("CAN backlog did not drain")
    frames = {0x180: [], 0x181: []}
    errors = 0
    samples = []
    start = time.monotonic()
    for index in range(13):
        port.write(b"WDG\r")
        reply = port.read_until(b"CVM0146# ", size=512)
        match = re.search(rb"enabled=1 timeout_ms=4000 feeds=(\d+) count=(\d+) inhibited=0", reply)
        if not match or not reply.endswith(b"CVM0146# "):
            raise RuntimeError(f"Missing watchdog status at sample {index}")
        feeds, count = map(int, match.groups())
        samples.append(feeds)
        print(f"{time.monotonic() - start:.3f}s feeds={feeds} count={count}", flush=True)
        if index == 12:
            break
        deadline = start + index + 1
        while time.monotonic() < deadline:
            msg = bus.recv(max(0, deadline - time.monotonic()))
            if msg is None:
                break
            if msg.is_error_frame:
                errors += 1
            elif not msg.is_extended_id and not msg.is_remote_frame and msg.arbitration_id in frames:
                frames[msg.arbitration_id].append(msg.timestamp)

    print(f"CAN error frames={errors}")
    for ident, stamps in frames.items():
        gaps = [(b - a) * 1000 for a, b in zip(stamps, stamps[1:])]
        if not gaps:
            raise RuntimeError(f"Insufficient frames for {ident:#x}")
        print(f"{ident:#x} n={len(stamps)} min/mean/max ms="
              f"{min(gaps):.3f}/{statistics.mean(gaps):.3f}/{max(gaps):.3f}")
    if errors or samples[-1] == samples[0] or any(b < a for a, b in zip(samples, samples[1:])):
        raise RuntimeError("Check CAN errors and watchdog progress")


if __name__ == "__main__":
    import can
    import serial

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--channel", type=int, required=True)
    args = parser.parse_args()
    with can.Bus(interface="kvaser", channel=args.channel, bitrate=500000) as bus:
        with serial.Serial(args.port, 115200, timeout=0.5, write_timeout=0.5) as port:
            print("Waiting for EVB startup banner", flush=True)
            time.sleep(5)
            observe(port, bus)
