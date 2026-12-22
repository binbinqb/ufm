/**
 * @file raw_tick.c
 * @brief Check CVM0146 raw time, legacy deadlines and the age of a queued CAN frame.
 */
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include "canif.h"
#include "dbc_comm.h"

struct tick_regs host_tick;
struct host_mcu cvm_mcu;
static can_rx_handler_t irq;
static bool accepted;
static unsigned dispatched;

static int install(int cmd, ...)
{
    va_list args;
    assert(cmd == CAN_IOCTL_ISR_RX0);
    va_start(args, cmd);
    irq = va_arg(args, can_rx_handler_t);
    va_end(args);
    return 0;
}

static int send_frame(const can_msg_t *msg) { (void)msg; return CAN_SEND_OK; }

static bool unpack(DbcComm *node, const can_msg_t *msg)
{
    (void)node;
    return msg->dlc == 8;
}

static void route(unsigned channel, const can_msg_t *msg, uint32_t received_ms)
{
    static const DbcComm_RxMsgInfoType cfg = {.id=0x100, .timeout_ms=200, .tryUnpack=unpack};
    static DbcComm_RxMsgType slot;
    DbcComm node = {.initialized=true, .rx={.enabled=true, .config=&cfg, .messages=&slot, .messageCount=1}};
    assert(channel == 0 && received_ms == 0);
    uint32_t age_ms = time_now_ms() - received_ms;
    accepted = DbcComm_TryReceiveTimed(&node, msg, age_ms, received_ms);
    ++dispatched;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const int wait_ms = atoi(argv[1]);
    time_init();
    assert(time_now_ms() == 0 && time_get(0) == 1);
    time_isr();
    assert(time_now_ms() == 1 && time_left(1) == 0);
    time_on_sync(-2);
    assert(time_now_ms() == UINT32_MAX);
    const time_t legacy_deadline = time_get(1);
    assert(legacy_deadline == 1 && time_left(legacy_deadline) == 2);
    time_isr();
    assert(time_now_ms() == 0 && time_left(legacy_deadline) == 1);

    static const can_bus_t bus = {.send=send_frame, .ioctl=install};
    canif_channel_t port = {.bus=&bus};
    const canif_route_t routes[] = {{.receive=route}};
    assert(canif_init(&port, 1, routes, 1) == 0);
    can_msg_t frame = {.id=0x100, .dlc=8};
    irq(&bus, &frame);
    for (int ms = 0; ms < wait_ms; ++ms)
        time_isr();
    assert(time_now_ms() == (uint32_t)wait_ms);
    canif_rx_run();
    assert(dispatched == 1 && accepted == (wait_ms < 200));
    return 0;
}
