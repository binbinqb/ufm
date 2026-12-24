"""Exercise the DbcComm contract without cantools, CanIf or an RTE."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class TestDbcComm(unittest.TestCase):
    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_scaled_encoding_boundaries(self):
        self.run_dbc(r"""
#include "dbc_scaled.h"
#include <assert.h>
#include <math.h>

int main(void)
{
    uint64_t raw = 0;
    assert(dbc_encode_scaled(2.5f, 1, 0, 4, true, &raw) && raw == 3);
    assert(dbc_encode_scaled(-2.5f, 1, 0, 4, true, &raw) && raw == UINT64_MAX - 2u);
    assert(dbc_encode_scaled(-8.0f, 1, 0, 4, true, &raw) && raw == UINT64_MAX - 7u);
    assert(!dbc_encode_scaled(-8.5f, 1, 0, 4, true, &raw));
    assert(!dbc_encode_scaled(7.5f, 1, 0, 4, true, &raw));
    assert(dbc_encode_scaled(-0.25f, 1, 0, 4, false, &raw) && raw == 0);
    assert(!dbc_encode_scaled(-0.5f, 1, 0, 4, false, &raw));
    assert(!dbc_encode_scaled(NAN, 1, 0, 64, true, &raw));
    assert(raw == 0);
    assert(!dbc_encode_scaled(INFINITY, 1, 0, 64, false, &raw));
    assert(!dbc_encode_scaled(1.0f, 0, 0, 4, false, &raw));
    assert(!dbc_encode_scaled(1.0f, 1, 0, 0, false, &raw));
    assert(!dbc_encode_scaled(1.0f, 1, 0, 65, false, &raw));
    assert(!dbc_encode_scaled(1.0f, 1, 0, 1, false, 0));
    return 0;
}
""")

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_period_and_timeout_boundaries(self):
        self.run_dbc(r"""
#include "dbc_comm.h"
#include <assert.h>

static unsigned sent;

static bool pack(DbcComm *obj, DbcComm_CanMsgType *msg)
{
    (void)obj;
    assert(msg->id == 0 && msg->dlc == 0 && !msg->ide && !msg->rtr);
    for (unsigned i = 0; i < sizeof(msg->data); ++i)
        assert(msg->data[i] == 0);
    msg->id = 0x180;
    msg->dlc = 8;
    return true;
}

static DbcComm_TxResult submit(DbcComm_CanNodeType node, const DbcComm_CanMsgType *msg,
                               bool latest_only)
{
    assert(node == 0 && msg->id == 0x180 && latest_only);
    ++sent;
    return DBC_TX_ACCEPTED;
}

static bool unpack(DbcComm *obj, const DbcComm_CanMsgType *msg)
{
    (void)obj;
    return msg->id == 0x100;
}

int main(void)
{
    const DbcComm_TxMsgInfoType txInfo[] = {
        {.id=0x181, .tryPack=pack}, {.id=0x180, .period_ms=20u, .tryPack=pack}
    };
    DbcComm_TxMsgType tx[2] = {0};
    const DbcComm_RxMsgInfoType rxInfo = {.id=0x100, .timeout_ms=80000u, .tryUnpack=unpack};
    DbcComm_RxMsgType rx = {0};
    DbcComm obj = {
        .tx = {.config=txInfo, .messages=tx, .messageCount=2},
        .rx = {.config=&rxInfo, .messages=&rx, .messageCount=1},
    };
    assert(DbcComm_Init(&obj, submit));
    assert(tx[0].phaseMs == 0 && tx[1].phaseMs == 0);
    assert(!DbcComm_SendByIndex(&obj, 2u));
    DbcComm_EnableTx(&obj, true);
    DbcComm_RunTx(&obj, 0);
    assert(!sent);
    DbcComm_Run(&obj);
    assert(sent == 1 && tx[1].phaseMs == 0);
    DbcComm_RunTx(&obj, 59);
    assert(sent == 2 && tx[1].phaseMs == 19);
    DbcComm_RunTx(&obj, 1);
    assert(sent == 3);
    DbcComm_EnableTx(&obj, false);
    DbcComm_RunTx(&obj, 20);
    assert(sent == 3);
    DbcComm_EnableTx(&obj, true);
    DbcComm_RunTx(&obj, 1);
    assert(sent == 4 && !obj.tx.packErrors);
    DbcComm_RunTx(&obj, UINT32_MAX);
    assert(sent == 5 && tx[1].phaseMs == 15);
    DbcComm_RunTx(&obj, 4);
    assert(sent == 5);
    DbcComm_RunTx(&obj, 1);
    assert(sent == 6 && tx[1].phaseMs == 0);

    /* Both the queued frame age and the elapsed interval exceed 16 bits. */
    DbcComm_EnableRx(&obj, true);
    const DbcComm_CanMsgType msg = {.id=0x100};
    assert(DbcComm_TryReceiveAged(&obj, &msg, 79999));
    assert(rx.elapsedMs == 79999 && rx.hasValid);
    DbcComm_RunRx(&obj, 1);
    assert(rx.isTimeout && !rx.hasValid);
    assert(!DbcComm_TryReceiveAged(&obj, &msg, 80000));
    assert(DbcComm_TryReceive(&obj, &msg));
    DbcComm_RunRx(&obj, 79999);
    assert(rx.elapsedMs == 79999 && !rx.isTimeout);
    DbcComm_RunRx(&obj, UINT32_MAX);
    assert(rx.isTimeout && !rx.hasValid);
    return 0;
}
""")

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_invalid_config_and_callback_state(self):
        self.run_dbc(r"""
#include "dbc_comm.h"
#include <assert.h>

static DbcComm obj;
static unsigned invalidations;

static void invalidated(void)
{
    const DbcComm_RxMsgType *rx = obj.rx.messages;
    assert(!rx->hasValid && rx->elapsedMs == 0);
    assert(rx->isTimeout == obj.rx.enabled);
    ++invalidations;
}

static bool unpack(DbcComm *dbc, const DbcComm_CanMsgType *msg)
{
    return dbc == &obj && msg->id == 1;
}

static bool wrong_id(DbcComm *dbc, DbcComm_CanMsgType *msg)
{
    (void)dbc;
    msg->id = 2;
    return true;
}

static DbcComm_TxResult unexpected_send(DbcComm_CanNodeType node,
                                       const DbcComm_CanMsgType *msg, bool latest)
{
    (void)node;
    (void)msg;
    (void)latest;
    assert(0);
    return DBC_TX_INVALID;
}

int main(void)
{
    DbcComm_RxMsgInfoType info = {.id=1, .timeout_ms=2, .tryUnpack=unpack,
                                  .onInvalidated=invalidated};
    DbcComm_RxMsgType rx = {0};
    DbcComm_CanMsgType msg = {.id=1};
    DbcComm_TxMsgInfoType txInfo = {.id=3, .tryPack=wrong_id};
    DbcComm_TxMsgType tx = {0};

    assert(!DbcComm_Init(0, unexpected_send));
    DbcComm_Run(0);
    obj.rx.messageCount = 1;
    DbcComm_Init(&obj, unexpected_send);
    assert(!obj.initialized);
    obj.rx.messages = &rx;
    DbcComm_Init(&obj, unexpected_send);
    assert(!obj.initialized);
    obj.rx.config = &info;
    obj.rx.messages = 0;
    assert(!DbcComm_Init(&obj, unexpected_send));
    obj.rx.messages = &rx;
    obj.node = DBCCOMM_NODE_NUM;
    DbcComm_Init(&obj, unexpected_send);
    DbcComm_EnableRx(&obj, true);
    DbcComm_Run(&obj);
    assert(!obj.initialized && !obj.rx.enabled);
    obj.node = DBCCOMM_NODE_0;
    obj.tx.messageCount = 1;
    obj.tx.messages = &tx;
    assert(!DbcComm_Init(&obj, unexpected_send));
    obj.tx.config = &txInfo;
    obj.tx.messages = 0;
    assert(!DbcComm_Init(&obj, unexpected_send));
    obj.tx.messages = &tx;
    assert(!DbcComm_Init(&obj, 0));
    txInfo.tryPack = 0;
    assert(!DbcComm_Init(&obj, unexpected_send));
    txInfo.tryPack = wrong_id;
    info.tryUnpack = 0;
    assert(!DbcComm_Init(&obj, unexpected_send));
    info.tryUnpack = unpack;
    assert(DbcComm_Init(&obj, unexpected_send));
    assert(obj.initialized);
    DbcComm_EnableTx(&obj, true);
    assert(!DbcComm_SendByIndex(&obj, 0) && obj.tx.packErrors == 1);
    DbcComm_EnableRx(&obj, true);
    DbcComm_RunRx(&obj, 2);
    assert(!invalidations);
    assert(DbcComm_TryReceive(&obj, &msg));
    DbcComm_RunRx(&obj, 2);
    DbcComm_RunRx(&obj, 2);
    assert(invalidations == 1);
    assert(DbcComm_TryReceive(&obj, &msg));
    DbcComm_EnableRx(&obj, false);
    DbcComm_EnableRx(&obj, false);
    assert(invalidations == 2);

    assert(!DbcComm_Init(&obj, 0));
    assert(!obj.initialized && !DbcComm_SendByIndex(&obj, 0));
    return 0;
}
""")

    def run_dbc(self, source):
        dbc = Path(__file__).resolve().parents[3] / "src/mid/dbc"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "rx.exe"
            subprocess.run(["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-I", dbc.parents[1] / "include", "-I", dbc, dbc / "dbc_comm.c", dbc / "dbc_rx.c", dbc / "dbc_tx.c", "-x", "c", "-", "-o", exe],
                           check=True, text=True, input=source)
            subprocess.run([exe], check=True, timeout=5)

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_explicit_send_clears_periodic_retry_without_resetting_phase(self):
        self.run_dbc(r"""
#include "dbc_comm.h"
#include <assert.h>

static unsigned periodic_attempts, explicit_attempts;
static uint8_t value, last_value;
static DbcComm_TxResult result = DBC_TX_ACCEPTED;

static bool pack(DbcComm *obj, DbcComm_CanMsgType *msg)
{
    (void)obj;
    msg->id = 0x180;
    msg->dlc = 1;
    msg->data[0] = value;
    return true;
}

static DbcComm_TxResult submit(DbcComm_CanNodeType node, const DbcComm_CanMsgType *msg,
                               bool latest_only)
{
    assert(node == 0 && msg->id == 0x180 && msg->dlc == 1);
    if (latest_only)
        ++periodic_attempts;
    else
        ++explicit_attempts;
    last_value = msg->data[0];
    return result;
}

int main(void)
{
    const DbcComm_TxMsgInfoType info = {.id=0x180, .period_ms=20, .tryPack=pack};
    DbcComm_TxMsgType slot = {0};
    DbcComm obj = {.tx = {.config=&info, .messages=&slot, .messageCount=1}};

    assert(DbcComm_Init(&obj, submit));
    DbcComm_EnableTx(&obj, true);
    DbcComm_RunTx(&obj, 1);
    assert(periodic_attempts == 1 && slot.phaseMs == 0);

    /* Cross two deadlines; the only attempt uses the current payload. */
    value = 22;
    result = DBC_TX_BUSY;
    DbcComm_RunTx(&obj, 43);
    assert(periodic_attempts == 2 && last_value == 22);
    assert(slot.phaseMs == 3 && slot.pending && slot.retryMs == 10);

    DbcComm_RunTx(&obj, 4);
    assert(periodic_attempts == 2 && slot.phaseMs == 7 && slot.retryMs == 6);
    result = DBC_TX_ACCEPTED;
    value = 33;
    assert(DbcComm_SendByIndex(&obj, 0));
    assert(explicit_attempts == 1 && last_value == 33);
    assert(slot.phaseMs == 7 && !slot.pending && slot.retryMs == 0);

    DbcComm_RunTx(&obj, 6); /* The old retry would have expired here. */
    assert(periodic_attempts == 2);
    DbcComm_RunTx(&obj, 6);
    assert(periodic_attempts == 2 && slot.phaseMs == 19);
    value = 44;
    DbcComm_RunTx(&obj, 1); /* Resume on the original 20 ms phase. */
    assert(periodic_attempts == 3 && explicit_attempts == 1 && last_value == 44);
    assert(slot.phaseMs == 0 && !slot.pending);
    return 0;
}
""")

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_receive_commit(self):
        self.run_dbc(r"""
#include "dbc_comm.h"
#include <assert.h>

static unsigned calls;
static bool reject(DbcComm *obj, const DbcComm_CanMsgType *msg)
{
    (void)obj;
    (void)msg;
    return false;
}
static bool decode(DbcComm *obj, const DbcComm_CanMsgType *msg)
{
    ++calls;
    if (msg->data[0] == 0xff) {
        assert(obj->rx.messages[0].isTimeout || obj->rx.messages[0].elapsedMs == 2);
        return false;
    }
    return true;
}
int main(void)
{
    const DbcComm_RxMsgInfoType info[] = {
        {.id=1, .timeout_ms=3, .tryUnpack=decode},
        {.id=1, .extended=true, .tryUnpack=decode},
        {.id=2, .timeout_ms=2, .tryUnpack=reject}
    };
    DbcComm_RxMsgType slot[3] = {0};
    DbcComm obj = {.rx = {.config=info, .messages=slot, .messageCount=3}};
    DbcComm_CanMsgType msg = {.id=1, .dlc=1};
    assert(DbcComm_Init(&obj, 0));
    assert(!DbcComm_TryReceive(&obj, &msg));
    DbcComm_EnableRx(&obj, true);
    assert(!DbcComm_TryReceive(0, &msg));
    assert(!DbcComm_TryReceive(&obj, 0));
    msg.rtr = 1;
    assert(!DbcComm_TryReceive(&obj, &msg));
    msg.rtr = 0;
    msg.dlc = 9;
    assert(!DbcComm_TryReceive(&obj, &msg));
    assert(!calls);
    msg.dlc = 1;
    DbcComm_Run(&obj);
    DbcComm_Run(&obj);
    msg.ide = 1;
    assert(DbcComm_TryReceive(&obj, &msg));
    assert(slot[0].elapsedMs == 2);
    msg.ide = 0;
    msg.data[0] = 0xff;
    assert(!DbcComm_TryReceive(&obj, &msg));
    DbcComm_Run(&obj);
    assert(slot[0].isTimeout && !slot[1].isTimeout);
    assert(!DbcComm_TryReceive(&obj, &msg));
    assert(slot[0].isTimeout);
    msg.data[0] = 0;
    assert(DbcComm_TryReceive(&obj, &msg));
    assert(!slot[0].isTimeout && slot[0].elapsedMs == 0 && calls == 4);
    uint32_t arrival = UINT32_MAX;
    uint32_t now = 1;
    assert(DbcComm_TryReceiveAged(&obj, &msg, now - arrival));
    assert(slot[0].elapsedMs == 2);
    DbcComm_RunRx(&obj, 1);
    assert(slot[0].isTimeout);
    assert(!DbcComm_TryReceiveAged(&obj, &msg, 3));
    assert(slot[0].isTimeout && calls == 5);
    assert(DbcComm_TryReceiveAged(&obj, &msg, 0));
    DbcComm_RunRx(&obj, UINT32_MAX);
    assert(slot[0].isTimeout);
    msg.id = 2;
    assert(slot[2].isTimeout);
    assert(!DbcComm_TryReceive(&obj, &msg));
    assert(slot[2].isTimeout && !slot[2].hasValid);

    /* The extended frame's zero timeout disables expiry even for a long wait. */
    msg.id = 1;
    msg.ide = 1;
    assert(DbcComm_TryReceiveAged(&obj, &msg, UINT32_MAX));
    DbcComm_RunRx(&obj, UINT32_MAX);
    assert(slot[1].hasValid && !slot[1].isTimeout && slot[1].elapsedMs == 0);
    return 0;
}
""")

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_canif_timestamps_and_queues(self):
        directory = Path(__file__).resolve().parents[3] / "src/mid/canif"
        with tempfile.TemporaryDirectory() as tmp:
            include = Path(tmp) / "ulp"
            include.mkdir()
            (include / "sys.h").write_text(r"""
#pragma once
#include <stdint.h>
#include <stddef.h>
#define CONFIG_CANIF_RX_QUEUE_SIZE 2
#define CONFIG_CANIF_TX_QUEUE_SIZE 1
#define CONFIG_CPU_CVM0146 1
uint32_t time_now_ms(void);
""")
            exe = Path(tmp) / "queue.exe"
            subprocess.run(["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-I", tmp, "-I", directory.parents[1] / "include", "-I", directory, directory / "canif.c", directory / "can_buf_rx.c", directory / "can_buf_tx.c",
                            "-x", "c", "-", "-o", exe], check=True, text=True, input=r"""
#include <assert.h>
#include <stdarg.h>
#include "canif.h"
static uint32_t now;
static unsigned calls, sent, last_value, dbc_rx, uds_rx, dbc_value;
static can_rx_handler_t irq;
uint32_t time_now_ms(void) { return now; }
static int install(int cmd, ...)
{
    va_list args;
    va_start(args, cmd);
    irq = va_arg(args, can_rx_handler_t);
    va_end(args);
    return 0;
}
static int submit(const can_msg_t *msg)
{
    assert(msg->id == 1);
    last_value = msg->data[0];
    ++sent;
    return 0;
}
static void route(unsigned ch, const can_msg_t *msg, uint32_t stamp)
{
    assert(ch == 0 && msg->id == calls + 1);
    assert(now - stamp == 4 - calls);
    ++calls;
}
static void dbc_route(unsigned ch, const can_msg_t *msg, uint32_t stamp)
{
    (void)stamp;
    assert(ch == 0 && msg->id == 0x100);
    ++dbc_rx;
    dbc_value = msg->data[0];
}
static void uds_route(unsigned ch, const can_msg_t *msg, uint32_t stamp)
{
    (void)stamp;
    assert(ch == 0 && msg->id == 0x7e0);
    ++uds_rx;
}
static int status(can_status_t *out)
{
    *out = (can_status_t){.state=CAN_NODE_ERROR_ACTIVE, .bus_off_generation=0U};
    return 0;
}
int main(void)
{
    can_bus_t bus = {.ioctl=install, .send=submit, .status=status};
    canif_channel_t port = {.bus=&bus};
    canif_rx_fence_t fence = {0};
    const canif_route_t routes[] = {
        {.mask=0x700, .receive=route},
        {.cid=0x100, .mask=CAN_MSK_SID, .receive=dbc_route, .rx_fence=&fence},
        {.cid=0x7e0, .mask=CAN_MSK_SID, .receive=uds_route}
    };
    can_msg_t msg = {.id=1};
    assert(!canif_rx_fence_arm(0, &fence));
    assert(canif_init(&port, 1, routes, sizeof(routes)/sizeof(routes[0])) == 0);
    assert(canif_send(1, &msg) == CANIF_TX_INVALID);
    port.bus_off = 1;
    assert(canif_send(0, &msg) == CANIF_TX_OFFLINE && can_tx_count(&port.tx_buf) == 0);
    port.bus_off = 0;
    assert(canif_send(0, &msg) == CANIF_TX_ACCEPTED);
    assert(canif_send(0, &msg) == CANIF_TX_BUSY && port.tx_drop == 2);
    now = UINT32_MAX - 1;
    irq(&bus, &msg);
    ++now;
    msg.id = 2;
    irq(&bus, &msg);
    irq(&bus, &msg);
    assert(port.rx_drop == 1);
    now = 2;
    canif_rx_run();
    assert(calls == 2 && sent == 0);
    canif_tx_run();
    assert(sent == 1 && can_tx_count(&port.tx_buf) == 0);

    /* The software queue retains only the latest periodic payload. */
    msg.id = 1;
    msg.data[0] = 10;
    assert(canif_send_latest(0, &msg) == CANIF_TX_ACCEPTED);
    msg.data[0] = 11;
    assert(canif_send_latest(0, &msg) == CANIF_TX_ACCEPTED && can_tx_count(&port.tx_buf) == 1);
    msg.ide = 1;
    assert(canif_send_latest(0, &msg) == CANIF_TX_BUSY);
    msg.ide = 0;
    assert(canif_send(0, &msg) == CANIF_TX_BUSY);
    canif_tx_run();
    assert(sent == 2 && last_value == 11 && can_tx_count(&port.tx_buf) == 0);

    /* The latest-state path cannot replace an ordinary FIFO frame. */
    msg.data[0] = 20;
    assert(canif_send(0, &msg) == CANIF_TX_ACCEPTED);
    msg.data[0] = 21;
    assert(canif_send_latest(0, &msg) == CANIF_TX_BUSY && can_tx_count(&port.tx_buf) == 1);
    canif_tx_run();
    assert(sent == 3 && last_value == 20 && can_tx_count(&port.tx_buf) == 0);

    /* Starting at ring index 2, both queued frames predate the fence. */
    msg.id = 0x100;
    msg.data[0] = 30;
    irq(&bus, &msg);
    msg.id = 0x7e0;
    irq(&bus, &msg);
    assert(canif_rx_fence_arm(0, &fence));
    assert(fence.first_new == 1U); /* The two older frames occupy physical slots 2 and 0. */
    canif_rx_run();
    assert(dbc_rx == 0 && uds_rx == 1 && fence.armed);

    /* The first new frame is UDS, so the fence must retire without a DBC match.
     * Both old and new frames share the same millisecond timestamp. */
    irq(&bus, &msg);
    msg.id = 0x100;
    msg.data[0] = 31;
    irq(&bus, &msg);
    canif_rx_run();
    assert(!fence.armed && dbc_rx == 1 && dbc_value == 31 && uds_rx == 2);

    /* Arming an empty queue accepts the next frame, even in the same tick. */
    assert(canif_rx_fence_arm(0, &fence));
    msg.data[0] = 32;
    irq(&bus, &msg);
    canif_rx_run();
    assert(dbc_rx == 2 && dbc_value == 32);
    return 0;
}
""")
            subprocess.run([exe], check=True, timeout=5)
