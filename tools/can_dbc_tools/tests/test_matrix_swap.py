"""Same BCM logic, two independently specified CAN wire layouts."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from can_dbc.generator import generate
from can_dbc.project import load, plan
from evb_matrix_fixture import COMMAND, DBC, HEARTBEAT, HEARTBEAT_ID, ROOT, prepare


HARNESS = r"""
#include "app_signals.h"
#include "dbc_bindings.h"
#include "evb_load_requests.h"
#include "golden.h"
#include <assert.h>

static DbcComm_TxResult unexpected_send(DbcComm_CanNodeType node,
                                         const DbcComm_CanMsgType *msg, bool latest)
{
    (void)node;
    (void)msg;
    (void)latest;
    assert(0);
    return DBC_TX_INVALID;
}

static bool receive(DbcComm_CanNodeType ch, uint32_t id, const uint8_t *data, uint8_t size,
                    uint32_t now)
{
    DbcComm_CanMsgType frame = {0};
    frame.id = id;
    frame.dlc = size;
    for (uint8_t i = 0; i < size; ++i)
    {
        frame.data[i] = data[i];
    }
    return dbc_bind_receive_timed(ch, &frame, 0, now);
}

static bcm_lamp_t lamp;
static void expect_outputs(uint32_t now, bool expected)
{
    app_signal_tick(now);
    evb_load_outputs_t loads = load_requests_run(&lamp, now, false);
    assert(loads.load0 == expected);
    assert(!loads.load1 && !loads.load2);
}

int main(void)
{
    rte_load_request_t value;
    app_signal_status_t st;

    assert(dbc_bind_init(unexpected_send, 0));
    app_signal_init();
    dbc_bind_enable_rx(DBCCOMM_NODE_0, true);
    dbc_bind_enable_rx(DBCCOMM_NODE_1, true);
    expect_outputs(0, false);
    assert(receive(DBCCOMM_NODE_1, HEARTBEAT_ID, heartbeat, sizeof(heartbeat), 0));

    assert(!receive(DBCCOMM_NODE_0, OTHER_COMMAND_ID, on, sizeof(on), 1));
    expect_outputs(1, false);
    assert(receive(DBCCOMM_NODE_0, COMMAND_ID, on, sizeof(on), 2));
    expect_outputs(2, true);
    assert(receive(DBCCOMM_NODE_0, COMMAND_ID, off, sizeof(off), 3));
    expect_outputs(3, false);

    assert(receive(DBCCOMM_NODE_0, COMMAND_ID, invalid, sizeof(invalid), 4));
    assert(app_signal_read_load0_request(&value, &st) && st.valid &&
           value == RTE_LOAD_REQUEST_INVALID);
    expect_outputs(4, false);

    assert(receive(DBCCOMM_NODE_0, COMMAND_ID, on, sizeof(on), 5));
    dbc_bind_rx_elapsed(199);
    assert(!receive(DBCCOMM_NODE_0, COMMAND_ID, on, sizeof(on)-1, 204));
    expect_outputs(204, true);
    dbc_bind_rx_elapsed(1);
    expect_outputs(205, false);
    assert(!app_signal_read_load0_request(&value, &st) && st.updated_ms == 5 &&
           st.generation == 4 && value == RTE_LOAD_REQUEST_ON);

    assert(receive(DBCCOMM_NODE_0, COMMAND_ID, on, sizeof(on), 206));
    expect_outputs(206, true);
    return 0;
}
"""


def golden(name):
    command_id, frames = COMMAND[name]
    other_id = next(i for n, (i, _) in COMMAND.items() if n != name)
    lines = [
        f"#define COMMAND_ID {command_id:#x}u",
        f"#define OTHER_COMMAND_ID {other_id:#x}u",
        f"#define HEARTBEAT_ID {HEARTBEAT_ID:#x}u",
    ]
    for label, data in (*frames.items(), ("heartbeat", HEARTBEAT)):
        octets = ", ".join(f"0x{byte:02X}" for byte in data)
        lines.append(f"static const uint8_t {label}[] = {{ {octets} }};")
    return "\n".join(lines) + "\n"


class TestMatrixSwap(unittest.TestCase):
    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_same_business_with_two_wire_layouts(self):
        with tempfile.TemporaryDirectory() as directory:
            temp = Path(directory)
            tasks = ROOT / "src/tasks/cvm0146_evb"
            public_headers = []
            for name in COMMAND:
                with self.subTest(profile=name):
                    base = temp / name
                    config = prepare(base, variant=name == "variant")
                    p = plan(load(config), config.parent)
                    generate(p)
                    public_headers.append(tuple((p.output / "rte" / f).read_bytes()
                                                for f in ("app_signals.h", "rte_types.h")))
                    (base / "golden.h").write_text(golden(name), encoding="ascii")
                    harness = base / "main.c"
                    harness.write_text(HARNESS, encoding="ascii")
                    exe = base / "matrix.exe"
                    subprocess.run(
                        ["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                         "-I", base, "-I", DBC.parents[1] / "include", "-I", DBC, "-I", tasks, "-I", p.output,
                         "-I", p.output / "rte", harness, tasks / "evb_load_requests.c",
                         tasks / "bcm_lamp.c", DBC / "dbc_comm.c", DBC / "dbc_rx.c", DBC / "dbc_tx.c",
                         # This fixture drives DBC directly. CanIf tables link in test_evb_startup.
                         *(src for src in sorted(p.output.glob("*.c"))
                           if src.name not in {"can_cfg.c", "canif_tables.c"}),
                         p.output / "rte/app_signals.c",
                         "-o", exe], check=True)
                    subprocess.run([exe], check=True, timeout=5)
            self.assertEqual(public_headers[0], public_headers[1])
