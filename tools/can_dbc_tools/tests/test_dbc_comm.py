"""Exercise the DbcComm contract without cantools, CanIf or an RTE."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class TestDbcComm(unittest.TestCase):
    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_receive_commit(self):
        dbc = Path(__file__).resolve().parents[3] / "src/mid/dbc"
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "rx.exe"
            subprocess.run(["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-I", dbc, dbc / "dbc_comm.c", dbc / "dbc_rx.c", dbc / "dbc_tx.c", "-x", "c", "-", "-o", exe],
                           check=True, text=True, input=r"""
#include "dbc_comm.h"
#include <assert.h>

static unsigned calls, legacy_calls;
static bool decode(DbcCommType *obj, const DbcComm_CanMsgType *msg)
{
    ++calls;
    if (msg->data[0] == 0xff) {
        assert(obj->rxMsgArray[0].isTimeout || obj->rxMsgArray[0].timeoutCnt == 2);
        return false;
    }
    return true;
}
static void legacy(DbcCommType *obj, const DbcComm_CanMsgType *msg)
{
    assert(!obj->rxMsgArray[2].isTimeout && msg->id == 2);
    ++legacy_calls;
}
int main(void)
{
    const DbcComm_RxMsgInfoType info[] = {
        {.id=1, .timeout_ms=3, .tryUnpack=decode},
        {.id=1, .extended=true, .tryUnpack=decode},
        {.id=2, .timeout_ms=2, .unpackMsg=legacy}
    };
    DbcComm_RxMsgType slot[] = {{.pInfo=info}, {.pInfo=info+1}, {.pInfo=info+2}};
    DbcCommType obj = {.rxMsgArray=slot, .rxMsgNum=3};
    DbcComm_ParamsType params = {.runFreq_kHz=1};
    DbcComm_CanMsgType msg = {.id=1, .length=1};
    DbcComm_Init(&obj, &params);
    assert(!DbcComm_TryReceive(&obj, 0, &msg));
    DbcComm_EnableRx(&obj, 0, true);
    assert(!DbcComm_TryReceive(&obj, DBCCOMM_NODE_NUM, &msg));
    assert(!DbcComm_TryReceive(&obj, 0, 0));
    msg.remote = 1;
    assert(!DbcComm_TryReceive(&obj, 0, &msg));
    msg.remote = 0;
    msg.length = 9;
    assert(!DbcComm_TryReceive(&obj, 0, &msg));
    assert(!calls);
    msg.length = 1;
    DbcComm_Run(&obj);
    DbcComm_Run(&obj);
    msg.extended = 1;
    assert(DbcComm_TryReceive(&obj, 0, &msg));
    assert(slot[0].timeoutCnt == 2);
    msg.extended = 0;
    msg.data[0] = 0xff;
    assert(!DbcComm_TryReceive(&obj, 0, &msg));
    DbcComm_Run(&obj);
    assert(slot[0].isTimeout && !slot[1].isTimeout);
    assert(!DbcComm_TryReceive(&obj, 0, &msg));
    assert(slot[0].isTimeout);
    msg.data[0] = 0;
    assert(DbcComm_TryReceive(&obj, 0, &msg));
    assert(!slot[0].isTimeout && slot[0].timeoutCnt == 0 && calls == 4);
    uint32_t arrival = UINT32_MAX;
    uint32_t now = 1;
    assert(DbcComm_TryReceiveAged(&obj, 0, &msg, now - arrival));
    assert(slot[0].timeoutCnt == 2);
    DbcComm_RunRx(&obj, 1);
    assert(slot[0].isTimeout);
    assert(!DbcComm_TryReceiveAged(&obj, 0, &msg, 3));
    assert(slot[0].isTimeout && calls == 5);
    assert(DbcComm_TryReceiveAged(&obj, 0, &msg, 0));
    DbcComm_RunRx(&obj, UINT32_MAX);
    assert(slot[0].isTimeout);
    msg.id = 2;
    assert(slot[2].isTimeout);
    DbcComm_ReceiveCanMsg(&obj, 0, &msg);
    assert(legacy_calls == 1);
    return 0;
}
""")
            subprocess.run([exe], check=True, timeout=5)

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_canif_timestamps_and_queues(self):
        directory = Path(__file__).resolve().parents[3] / "src/mid/canif"
        with tempfile.TemporaryDirectory() as tmp:
            include = Path(tmp) / "ulp"
            include.mkdir()
            (include / "can.h").write_text(r"""
#pragma once
#include <stdint.h>
#include <stddef.h>
#define CONFIG_CANIF_RX_QUEUE_SIZE 2
#define CONFIG_CANIF_TX_QUEUE_SIZE 1
#define CAN_MSK_EID 0x1fffffffu
#define CAN_MSK_SID 0x7ffu
#define CAN_CID_IDE 0x80000000u
#define CAN_CID_RTR 0x40000000u
#define CAN_IOCTL_ISR_RX0 1
typedef struct { unsigned id, ide, rtr, dlc; unsigned char data[8]; } can_msg_t;
typedef struct { int (*ioctl)(int, ...); int (*send)(can_msg_t *); } can_bus_t;
typedef void (*can_rx_handler_t)(const can_bus_t *, can_msg_t *);
uint32_t time_get(int ms);
""")
            exe = Path(tmp) / "queue.exe"
            subprocess.run(["gcc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-I", tmp, "-I", directory, directory / "canif.c",
                            "-x", "c", "-", "-o", exe], check=True, text=True, input=r"""
#include <assert.h>
#include <stdarg.h>
#include "canif.h"
static uint32_t now;
static unsigned calls, sent, last_value, dbc_rx, uds_rx, dbc_value;
static can_rx_handler_t irq;
uint32_t time_get(int ms) { return now + ms; }
static int install(int cmd, ...)
{
    va_list args;
    va_start(args, cmd);
    irq = va_arg(args, can_rx_handler_t);
    va_end(args);
    return 0;
}
static int submit(can_msg_t *msg)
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
static void dbc_route(unsigned ch, const can_msg_t *msg)
{
    assert(ch == 0 && msg->id == 0x100);
    ++dbc_rx;
    dbc_value = msg->data[0];
}
static void uds_route(unsigned ch, const can_msg_t *msg)
{
    assert(ch == 0 && msg->id == 0x7e0);
    ++uds_rx;
}
int main(void)
{
    can_bus_t bus = {install, submit};
    canif_channel_t port = {.bus=&bus};
    canif_rx_fence_t fence = {0};
    const canif_route_t routes[] = {
        {.mask=0x700, .receive_timed=route},
        {.cid=0x100, .mask=CAN_MSK_SID, .receive=dbc_route, .rx_fence=&fence},
        {.cid=0x7e0, .mask=CAN_MSK_SID, .receive=uds_route}
    };
    can_msg_t msg = {.id=1};
    assert(!canif_rx_fence_arm(0, &fence));
    assert(canif_init(&port, 1, routes, sizeof(routes)/sizeof(routes[0])) == 0);
    assert(canif_send(1, &msg) == CANIF_TX_INVALID);
    port.bus_off = 1;
    assert(canif_send(0, &msg) == CANIF_TX_OFFLINE && !port.pending);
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
    assert(sent == 1 && !port.pending);

    /* The software queue retains only the latest periodic payload. */
    msg.id = 1;
    msg.data[0] = 10;
    assert(canif_send_latest(0, &msg) == CANIF_TX_ACCEPTED);
    msg.data[0] = 11;
    assert(canif_send_latest(0, &msg) == CANIF_TX_ACCEPTED && port.pending == 1);
    msg.ide = 1;
    assert(canif_send_latest(0, &msg) == CANIF_TX_BUSY);
    msg.ide = 0;
    assert(canif_send(0, &msg) == CANIF_TX_BUSY);
    canif_tx_run();
    assert(sent == 2 && last_value == 11 && !port.pending);

    /* The latest-state path cannot replace an ordinary FIFO frame. */
    msg.data[0] = 20;
    assert(canif_send(0, &msg) == CANIF_TX_ACCEPTED);
    msg.data[0] = 21;
    assert(canif_send_latest(0, &msg) == CANIF_TX_BUSY && port.pending == 1);
    canif_tx_run();
    assert(sent == 3 && last_value == 20 && !port.pending);

    /* Starting at ring index 2, both queued frames predate the fence. */
    msg.id = 0x100;
    msg.data[0] = 30;
    irq(&bus, &msg);
    msg.id = 0x7e0;
    irq(&bus, &msg);
    assert(port.head < port.tail);
    assert(canif_rx_fence_arm(0, &fence));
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
