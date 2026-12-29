from pathlib import Path
import argparse
from contextlib import nullcontext
import tempfile
import hashlib
import json
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(argv, cwd, log):
    proc = subprocess.run([str(arg) for arg in argv], cwd=cwd,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30,
                          creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    log.write_bytes(proc.stdout)
    return {"argv": [str(arg) for arg in argv], "rc": proc.returncode,
            "sha256": sha(log),
            "stdout": proc.stdout.decode("utf-8", "replace").strip()}


def verify(root, group, requested_cases=None, managed=False, cold_probe=False, lifecycle=False):
    managed = managed or cold_probe or lifecycle
    root = root.resolve()
    prod = root / "project/evb_body_demo"
    src = root / "src"
    gen = prod / "generated"
    preset = root / "configs/evb_body_demo.config"
    if managed:
        preset = root / "configs/evb_body_demo_managed.config"
    if cold_probe:
        preset = root / "configs/evb_body_demo_cold_probe.config"
    target_config = gen / "ulp/config.h"
    cases = ["authority", "timeouts", "bus0", "bus1", "gen0", "gen1", "tx0", "tx1",
             "txg0", "txg1", "io", "analog", "unready", "pwm_failure", "event_queue", "blink",
             "event_partial", "adc0_unready", "adc1_unready", "remote_fence",
             "pwm_pin0_fail", "pwm_pin1_fail", "pwm_pin2_fail", "txp0", "txp1", "zero_poll",
             "tx_schedule", "tx_schedule_mode"]
    if managed:
        cases = ["identity", "epoch-mismatch", "protocol-only", "owners", "cold", "enable", "open-race", "passive",
                 "late-release", "late-disallow", "late-policy", "local", "generation", "late-event", "zero-gap", "stop-overflow", "abort",
                 "abort-fail", "commit-rx", "commit-wake", "prepare-rx", "committed", "committed-status"]
    if cold_probe:
        cases = ["probe-start", "probe-unproven", "probe-prepare-fail", "probe-attach-status",
                 "probe-enable-fail", "probe-open-race", "probe-contain-unknown", "probe-gen0",
                 "probe-busoff1", "probe-tx-status", "probe-tx-gen", "probe-nonfault", "probe-committed",
                 "probe-close-error", "probe-commit-close-error"]
    if lifecycle:
        if cold_probe:
            raise ValueError("choose either lifecycle or cold probe")
        # 使用实际产品生成文件，避免临时重新生成掩盖过期的配置。
        cases = ["nm-stop", "nm-deny", "nm-generation", "nm-restart-fail"]
    if requested_cases:
        assert all(case in cases for case in requested_cases), requested_cases
        cases = requested_cases
    result = {"scenarios": cases, "abi": {}}
    shim = group / "shim/ulp"
    shim.mkdir(parents=True)
    (shim / "sys.h").write_text(
        "#ifndef __SYS_H__\n#define __SYS_H__\n"
        '#include "ulp/config.h"\n'
        "#include <stddef.h>\n#include <stdint.h>\n"
        "uint32_t time_now_ms(void);\n"
        "void sys_init(void);\nvoid sys_update(void);\nvoid sys_feed(void);\n#endif\n",
        encoding="ascii")
    if target_config.is_file() and not managed:
        cfg = target_config.read_text(encoding="utf-8-sig")
        (shim / "config.h").write_text(cfg, encoding="utf-8")
        result["config_source"] = str(target_config)
    else:
        cfg = preset.read_text(encoding="utf-8-sig")
        names = ["CONFIG_CPU_CVM0146", "CONFIG_DRIVER_PWM2", "CONFIG_CANIF_RX_QUEUE_SIZE",
                 "CONFIG_CANIF_TX_QUEUE_SIZE"]
        if managed:
            names.append("CONFIG_CAN_MANAGED")
        if cold_probe:
            names.append("CONFIG_EVB_BODY_DEMO_COLD_PROBE")
        selected = {}
        for name in names:
            val = re.search(rf"^{name}=(y|[0-9]+)$", cfg, re.M)
            if not val:
                raise ValueError(f"required Host-test configuration not found in product preset: {name}")
            selected[name] = "1" if val[1] == "y" else val[1]
        if lifecycle:
            selected["CONFIG_EVB_BODY_DEMO_NM_PROBE"] = 1
        (shim / "config.h").write_text(
            "#pragma once\n" + "".join(f"#define {k} {v}\n" for k, v in selected.items()),
            encoding="ascii")
        result["config_source"] = str(preset)
        result["matched_preset_subset"] = selected
    result["config_sha256"] = sha(shim / "config.h")
    includes = [shim.parent, gen, gen / "rte", prod, src / "include",
                src / "boards/cvm0146_evb", src / "mid/canif", src / "mid/dbc"]
    codes = [prod / f for f in ("main.c", "body_app.c", "board_io.c", "demo_signals.c", "comm.c")]
    codes += [src / "mid/canif" / f for f in ("canif.c", "can_buf_rx.c", "can_buf_tx.c")]
    codes += [src / "mid/dbc" / f for f in ("dbc_comm.c", "dbc_rx.c", "dbc_tx.c")]
    codes += sorted(gen.rglob("*.c"))
    harness = HERE / "test_demo.c"
    supporting = []
    wrappers = ["-Wl,--wrap=app_signal_request_button_event"]
    if managed:
        harness = prod / "tests/test_managed.c"
        supporting = [prod / "tests/test_demo.c", src / "include/ulp/can_sm.h",
                      src / "include/ulp/com_m.h", src / "include/ulp/canif_managed.h"]
        codes += [src / "mid/can_sm/can_sm.c", src / "mid/com_m/com_m.c"]
        wrappers += ["-Wl,--wrap=body_app_step", "-Wl,--wrap=board_io_apply",
                     "-Wl,--wrap=demo_publish", "-Wl,--wrap=body_events_publish"]
    if cold_probe:
        supporting.append(harness)
        harness = prod / "tests/test_cold_probe.c"
        wrappers.append("-Wl,--wrap=canif_managed_set_gate")
    if lifecycle:
        codes.append(src / "mid/can_nm/can_nm.c")
    inputs = {str(f): sha(f) for f in [*codes, harness, preset, *supporting]}
    result["source_sha256"] = inputs
    gcc = shutil.which("gcc")
    if gcc is None:
        raise SystemExit("Body Demo Host test needs GCC and the GNU linker on PATH.")
    for abi, extra in (("native", []), ("short-enum", ["-fshort-enums"])):
        folder = group / abi
        folder.mkdir()
        exe = folder / "probe.exe"
        common = [gcc, "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
                  "-D__GPIO=", "-include", str(shim / "sys.h"), *extra, *["-I" + str(p) for p in includes]]
        build_main = run([*common, "-Dmain=body_demo_firmware_main", "-c", codes[0],
                          "-o", folder / "firmware_main.o"], folder, folder / "main-build.log")
        build = run([*common, "-Wno-pointer-to-int-cast", *codes[1:], harness,
                     folder / "firmware_main.o", *wrappers, "-o", exe],
                    folder, folder / "build.log") if build_main["rc"] == 0 else None
        rows = {}
        if build and build["rc"] == 0:
            for case in cases:
                rows[case] = run([exe, case], folder, folder / (case + ".log"))
                print(abi, case, rows[case]["rc"], rows[case]["stdout"], flush=True)
        result["abi"][abi] = {"main": build_main, "build": build, "cases": rows}
        if not rows:
            print(abi, "build", build_main["stdout"], build and build["stdout"], flush=True)
    result["inputs_unmodified"] = all(sha(Path(f)) == h for f, h in inputs.items())
    by_abi = [result["abi"][abi]["cases"] for abi in ("native", "short-enum")]
    result["all_case_traces_identical"] = (
        list(by_abi[0]) == list(by_abi[1]) == cases and
        all(by_abi[0][case]["sha256"] == by_abi[1][case]["sha256"] for case in cases))
    (group / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    assert result["inputs_unmodified"]
    assert all(len(rows) == len(cases) and all(r["rc"] == 0 for r in rows.values()) for rows in by_abi)
    assert result["all_case_traces_identical"]


def main():
    parser = argparse.ArgumentParser(
        description="Test the native EVB Body Demo firmware entry with Host I/O substitutes.")
    parser.add_argument("--root", type=Path, default=HERE.parents[2])
    parser.add_argument("--output", type=Path, help="new directory for retained logs and executables")
    parser.add_argument("--case", action="append", help="restrict the run to named scenarios")
    parser.add_argument("--managed", action="store_true", help="run A1 managed Demo cases")
    parser.add_argument("--cold-probe", action="store_true", help="run A2 cold-probe role scenarios")
    parser.add_argument("--lifecycle", action="store_true", help="CAN-12 managed NM bench")
    args = parser.parse_args()
    if args.output is not None:
        args.output.mkdir(parents=True, exist_ok=False)
        workspace = nullcontext(str(args.output.resolve()))
    else:
        workspace = tempfile.TemporaryDirectory(prefix="ufm-body-demo-host-")
    with workspace as folder:
        verify(args.root, Path(folder), args.case, args.managed, args.cold_probe, args.lifecycle)


if __name__ == "__main__":
    main()

