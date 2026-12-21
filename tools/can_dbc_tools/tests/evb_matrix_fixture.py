"""Build an isolated EVB matrix variant without changing the production inputs."""
import argparse
import json
from pathlib import Path
import re
import sys

TOOLS = Path(__file__).resolve().parents[1]
ROOT = TOOLS.parents[1]
DBC = ROOT / "src/mid/dbc"
CONFIG = ROOT / "src/tasks/cvm0146_evb/config"

# Manually transcribed from the wire layouts, not generated with cantools.
# Byte 0 bit 6 enables outputs, bytes 2/3 set 500 ms, bytes 4/5 set 250 ms.
# Default Load0Request is byte 0 bits 1:0; variant is byte 7 bits 3:2.
COMMAND = {
    "original": (0x100, {
        "off": bytes.fromhex("40 07 F4 01 FA 00 00 00"),
        "on": bytes.fromhex("41 07 F4 01 FA 00 00 00"),
        "invalid": bytes.fromhex("43 07 F4 01 FA 00 00 00"),
    }),
    "variant": (0x105, {
        "off": bytes.fromhex("40 07 F4 01 FA 00 00 04"),
        "on": bytes.fromhex("40 07 F4 01 FA 00 00 00"),
        "invalid": bytes.fromhex("40 07 F4 01 FA 00 00 0C"),
    }),
}
HEARTBEAT_ID = 0x251
HEARTBEAT = b"\x10"  # Tester authority in bit 4.


def replace_one(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Unexpected EVB reference: {old}")
    return text.replace(old, new)


def prepare(base, variant):
    """Write the fixture into a new/empty directory; keep the application model unchanged."""
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    if any(base.iterdir()):
        raise ValueError(f"Fixture directory is not empty: {base}")
    config = json.loads((CONFIG / "cvm0146_evb.json").read_text(encoding="utf-8"))
    config["output"] = "generated_evb"
    for bus in config["buses"]:
        bus["dbc"] = str((CONFIG / bus["dbc"]).resolve())
    config["app_bindings"] = str(CONFIG / "cvm0146_evb_bindings.json")

    if variant:
        path = Path(config["buses"][0]["dbc"])
        dbc = path.read_text(encoding="utf-8-sig")
        # Update BO_/SG_/VAL_ references to the same frame, not unrelated values.
        dbc = re.sub(r"(?m)^((?:BO_|CM_ (?:BO_|SG_)|BA_ \"[^\"]+\" (?:BO_|SG_)|VAL_) )256(?= )",
                     r"\g<1>261", dbc)
        if "BO_ 261 EvbActuatorCmd:" not in dbc:
            raise ValueError("Missing original actuator command frame")
        dbc = replace_one(dbc, " SG_ Load0Request : 0|2@1+", " SG_ Load0Request : 58|2@1+")
        dbc = replace_one(dbc, 'VAL_ 261 Load0Request 0 "Off" 1 "On"',
                          'VAL_ 261 Load0Request 0 "On" 1 "Off"')
        (base / "variant_can0.dbc").write_text(dbc, encoding="utf-8")
        config["buses"][0]["dbc"] = "variant_can0.dbc"

        source = Path(config["app_bindings"])
        bindings = json.loads(source.read_text(encoding="utf-8"))
        bindings["model"] = str((source.parent / bindings["model"]).resolve())
        item, = [s for s in bindings["signals"] if s["name"] == "load0_request"]
        item["raw_values"] = ["ON", "OFF", "BLINK", "INVALID"]
        (base / "variant_bindings.json").write_text(json.dumps(bindings, indent=2) + "\n",
                                                    encoding="utf-8")
        config["app_bindings"] = "variant_bindings.json"

    path = base / "profile.json"
    path.write_text(json.dumps(config, indent=2) + "\n", encoding="utf-8")
    return path


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(TOOLS))
    from can_dbc.generator import generate
    from can_dbc.project import load, plan

    profile = prepare(args.directory, variant=True)
    project = plan(load(profile), profile.parent)
    generate(project)
    print(project.output)
