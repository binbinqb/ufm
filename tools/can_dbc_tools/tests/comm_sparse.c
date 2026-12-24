/* 两个物理通道，只有 CAN3 使用 DBC。故意将 CAN3 放在数组第一项。 */
#include <assert.h>
#include <stdarg.h>
#include "comm.h"
#include "canif_cfg.h"
#include "dbc_bindings.h"

static can_rx_handler_t receive;
static DbcComm_TrySendCanMsgType send_dbc;
static bool rx_enabled, tx_enabled;
static unsigned received, submitted;

static int install(int cmd, ...)
{
    assert(cmd == CAN_IOCTL_ISR_RX0);
    va_list args;
    va_start(args, cmd);
    receive = va_arg(args, can_rx_handler_t);
    va_end(args);
    return 0;
}

static int send3(const can_msg_t *msg)
{
    assert(msg->id == 0x123);
    ++submitted;
    return CAN_SEND_OK;
}

static int send0(const can_msg_t *msg)
{
    (void)msg;
    assert(false);
    return CAN_SEND_ERROR;
}

static int status(can_status_t *out)
{
    *out = (can_status_t){.state=CAN_NODE_ERROR_ACTIVE, .bus_off_generation=0U};
    return 0;
}

const can_bus_t can0 = {.ioctl=install, .send=send0, .status=status};
const can_bus_t can3 = {.ioctl=install, .send=send3, .status=status};
canif_channel_t comm_ports[] = {
    {.bus=&can3, .channel=3},
    {.bus=&can0, .channel=0}
};
const unsigned comm_port_count = 2;
static canif_rx_fence_t fence;
const canif_route_t comm_routes[] = {
    {.channel=3, .receive=comm_dbc_receive, .rx_fence=&fence}
};
const unsigned comm_route_count = 1;

uint32_t time_now_ms(void)
{
    return UINT32_MAX;
}

bool dbc_bind_init(DbcComm_TrySendCanMsgType send, DbcComm_CanNodeType *failed)
{
    (void)failed;
    send_dbc = send;
    return true;
}

bool dbc_bind_rx_enabled(DbcComm_CanNodeType node)
{
    assert(node == DBCCOMM_NODE_3);
    return rx_enabled;
}

void dbc_bind_enable_rx(DbcComm_CanNodeType node, bool enable)
{
    assert(node == DBCCOMM_NODE_3 && fence.armed);
    rx_enabled = enable;
}

void dbc_bind_enable_tx(DbcComm_CanNodeType node, bool enable)
{
    assert(node == DBCCOMM_NODE_3);
    tx_enabled = enable;
}

bool dbc_bind_receive_timed(DbcComm_CanNodeType node, const DbcComm_CanMsgType *msg,
                            uint32_t age_ms, uint32_t stamp)
{
    assert(node == DBCCOMM_NODE_3 && msg->id == 0x123);
    assert(age_ms == 2 && stamp == UINT32_MAX);
    ++received;
    return true;
}

static unsigned rx_count, tx_count;
static uint32_t rx_ms[2], tx_ms[2];

void dbc_bind_rx_elapsed(uint32_t ms)
{
    assert(ms > 0);
    assert(rx_count < 2);
    rx_ms[rx_count++] = ms;
}

void dbc_bind_tx_elapsed(uint32_t ms)
{
    assert(ms > 0);
    assert(tx_count < 2);
    tx_ms[tx_count++] = ms;
}

static void check_round(uint32_t now, uint32_t elapsed, unsigned before, unsigned after)
{
    /* 每个阶段只能推进本方向的时间，零增量仍要服务队列。 */
    comm_rx_run(now, elapsed);
    assert(rx_count == after);
    assert(tx_count == before);
    comm_tx_run(elapsed);
    assert(rx_count == after);
    assert(tx_count == after);
}

int main(void)
{
    can_msg_t msg = {.id=0x123};
    assert(comm_init() == 0 && rx_enabled && tx_enabled);
    receive(&can0, &msg);
    receive(&can3, &msg);
    comm_rx_run(1, 0);
    assert(received == 1 && !fence.armed);
    assert(send_dbc(DBCCOMM_NODE_3, &msg, true) == DBC_TX_ACCEPTED);
    comm_tx_run(0);
    assert(submitted == 1);
    assert(rx_count == 0 && tx_count == 0);

    check_round(8, 7, 0, 1);
    check_round(8, 0, 1, 1);
    check_round(11, 3, 1, 2);
    assert(rx_ms[0] == 7 && rx_ms[1] == 3);
    assert(tx_ms[0] == 7 && tx_ms[1] == 3);
    return 0;
}
