"""Verify Body Demo wire goldens against an independent bit walker and the real codecs."""

import argparse
from contextlib import nullcontext
import hashlib
import json
import math
from pathlib import Path
import shutil
import subprocess
import tempfile

import cantools
from cantools.database.can.c_source import camel_to_snake_case as snake

HERE = Path(__file__).resolve().parent
GOLDENS = HERE / "wire_goldens.json"


def bit_locations(field):
    """Yield (wire bit index, raw bit index) in DBC bit-order semantics."""
    start = field["start"]
    width = field["width"]
    if field["endian"] == "I":
        for raw_bit in range(width):
            yield start + raw_bit, raw_bit
        return
    pos = start
    for raw_bit in range(width - 1, -1, -1):
        yield pos, raw_bit
        if pos % 8 == 0:
            pos += 15
        else:
            pos -= 1


def pack_manual(spec, values):
    packed = bytearray(spec["dlc"])
    occupied = set()
    for field in spec["fields"]:
        val = values[field["name"]]
        for pos, src in bit_locations(field):
            assert 0 <= pos < 8 * spec["dlc"] and pos not in occupied
            occupied.add(pos)
            packed[pos // 8] |= ((val >> src) & 1) << (pos % 8)
    return bytes(packed)


def decode_exact(message, payload):
    if len(payload) != message.length:
        raise ValueError("payload does not match configured DLC")
    return message.decode(payload, decode_choices=False, scaling=False,
                          allow_truncated=False, allow_excess=False)


def assert_dlc_rejected(message, payload):
    try:
        decode_exact(message, payload)
    except ValueError:
        return
    raise AssertionError(f"{message.name}: malformed DLC accepted")



def verify_spec(message, spec):
    assert message.name == spec["name"] and message.length == spec["dlc"]
    assert not message.is_extended_frame and not message.is_fd
    producer = "Tester" if spec["dir"] == "rx" else "Demo"
    assert message.senders == [producer]
    assert (message.cycle_time or 0) == spec["period"]
    expected = {f["name"]: f for f in spec["fields"]}
    assert len(message.signals) == len(expected)
    for wire in message.signals:
        field = expected[wire.name]
        byte_order = "little_endian" if field["endian"] == "I" else "big_endian"
        assert (wire.start, wire.length, wire.byte_order, wire.is_signed) == (
            field["start"], field["width"], byte_order, False)
        assert math.isclose(wire.scale, field["scale"]) and wire.offset == 0
        assert math.isclose(wire.minimum, field["minimum_raw"] * field["scale"])
        assert math.isclose(wire.maximum, field["maximum_raw"] * field["scale"])


def verify_vectors(product, output):
    gold = json.loads(GOLDENS.read_text(encoding="utf-8"))
    frames = {spec["id"]: spec for spec in gold["frames"]}
    network = {
        bus: cantools.database.load_file(str(product / "config" / f"can{bus}.dbc"), strict=True)
        for bus in (0, 1)
    }
    for bus, dbc in network.items():
        assert len(dbc.messages) == sum(spec["bus"] == bus for spec in frames.values())
    get_message = lambda spec: network[spec["bus"]].get_message_by_frame_id(spec["id"])
    for spec in frames.values():
        verify_spec(get_message(spec), spec)

    lines = ['#include <assert.h>', '#include <stdint.h>', '#include <string.h>',
             '#include <stdio.h>', '#include "dbc_generated_can0.h"',
             '#include "dbc_generated_can1.h"', 'int main(void) {']
    for vector in gold["vectors"]:
        case = vector["case"]
        spec = frames[int(vector["id"], 0)]
        message = get_message(spec)
        payload = bytes.fromhex(vector["payload"])
        values = vector["raw"]
        assert len(payload) == spec["dlc"] and pack_manual(spec, values) == payload, case
        assert message.encode(values, scaling=False, padding=False, strict=True) == payload, case
        assert decode_exact(message, payload) == values, case
        assert_dlc_rejected(message, payload[:-1])
        assert_dlc_rejected(message, payload + b"\x00")

        tag = f'dbc_generated_can{spec["bus"]}_{snake(spec["name"])}'
        n = spec["dlc"]
        literal = ", ".join(f"0x{byte:02x}" for byte in payload)
        lines += [
            f'{{ struct {tag}_t source = {{0}}, decoded = {{0}};',
            f'uint8_t encoded[{n}] = {{0}};',
            f'const uint8_t expected[{n}] = {{{literal}}};',
        ]
        lines.extend(f"source.{snake(name)} = {value}ULL;" for name, value in values.items())
        lines += [
            f"assert({tag}_pack(encoded, &source, sizeof(encoded)) == {n});",
            "assert(memcmp(encoded, expected, sizeof(expected)) == 0);",
            f"assert({tag}_unpack(&decoded, expected, sizeof(expected)) == 0);",
        ]
        lines.extend(f"assert(decoded.{snake(name)} == {value}ULL);"
                     for name, value in values.items())
        lines += ["}", f'puts("{case}: PASS");']
    for msg_id, field, value in gold["rx_invalid_range_predicates"]:
        spec = frames[msg_id]
        tag = f'dbc_generated_can{spec["bus"]}_{snake(spec["name"])}'
        lines.append(f"assert(!{tag}_{snake(field)}_is_in_range({value}U));")
    for field in ("pot1_voltage", "pot2_voltage", "vbat_voltage"):
        lines.append(f"assert(dbc_generated_can1_analog_state_{field}_is_in_range(65535U));")
    lines += ['puts("Negative raw range and legal sentinel predicates: PASS");', 'return 0;', '}']

    gcc = shutil.which("gcc")
    if gcc is None:
        raise SystemExit("The Body Demo wire oracle needs GCC on PATH.")
    code = output / "codec_probe.c"
    code.write_text("\n".join(lines) + "\n", encoding="ascii")
    generated = product / "generated"
    trace = []
    for abi, options in (("native", []), ("short-enum", ["-fshort-enums"])):
        exe = output / (abi + ".exe")
        argv = [gcc, "-std=c99", "-Wall", "-Wextra", "-Werror", *options,
                "-I" + str(generated), str(code),
                str(generated / "dbc_generated_can0.c"),
                str(generated / "dbc_generated_can1.c"), "-o", str(exe)]
        subprocess.run(argv, cwd=output, check=True, timeout=30)
        result = subprocess.run([str(exe)], cwd=output, capture_output=True,
                                check=True, timeout=10)
        (output / (abi + "-trace.txt")).write_bytes(result.stdout)
        trace.append(result.stdout)
    assert trace[0] == trace[1]
    summary = {
        "cantools": cantools.__version__, "frames": len(frames),
        "hand_vectors": len(gold["vectors"]),
        "exact_length_negative_checks": 2 * len(gold["vectors"]),
        "raw_range_negative_checks": len(gold["rx_invalid_range_predicates"]),
        "two_abis_trace_sha256": hashlib.sha256(trace[0]).hexdigest(),
    }
    (output / "result.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary, ensure_ascii=True), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=HERE.parents[2])
    parser.add_argument("--output", type=Path, help="new directory for retained codec evidence")
    args = parser.parse_args()
    if cantools.__version__ != "45.3.1":
        raise SystemExit("Install the pinned cantools==45.3.1 from tools/can_dbc_tools/requirements.txt.")
    if args.output is not None:
        args.output.mkdir(parents=True, exist_ok=False)
        workspace = nullcontext(str(args.output.resolve()))
    else:
        workspace = tempfile.TemporaryDirectory(prefix="ufm-body-demo-wire-")
    with workspace as folder:
        verify_vectors(args.root.resolve() / "project/evb_body_demo", Path(folder))


if __name__ == "__main__":
    main()

