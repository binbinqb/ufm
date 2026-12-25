/**
 * @file    comm.c
 * @brief   Connect body demo DBC bindings to two CanIf channels.
 * @details Only the foreground accesses product state. CanIf owns RX ISR
 *          queues and TX requests; this file retains observed communication
 *          discontinuities so fresh data cannot revive an old remote command.
 * @par File type
 * Product communication implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 * @version V0.2
 */
/*
 * Board init -> comm_init -> dbc_bind_init -> canif_init -> refresh_rx
 * Loop RX    -> canif_status_run (elapsed > 0) -> observe_ports -> refresh_rx
 *            -> dbc_bind_rx_elapsed -> observe_permit -> canif_rx_run
 *                   receive -> dbc_bind_receive_timed -> observe_permit
 * APP        -> comm_enter_remote / comm_take_permit_gap
 *            -> comm_event_send -> can0_button_event_send
 * Loop TX    -> dbc_bind_tx_elapsed -> canif_tx_run -> observe_ports
 *
 * Fault at RX or TX:
 *   Observe fault/generation change -> latch port_gap
 *   Next RX step -> disable node -> arm fence on recovery -> enable node
 * CAN1 also latches permit_gap; CAN0 does not revoke CAN1 (RGB) authority.
 * Fault observed only during TX is retained even if the next RX poll is healthy.
 */

#include "comm.h"
#include "app_signals.h"
#include "canif.h"
#include "dbc_bindings.h"

enum { PORT_COUNT = 2 };

static void receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms);

static canif_channel_t ports[PORT_COUNT] = {
    {.bus = &can0, .channel = 0},
    {.bus = &can1, .channel = 1},
};

static canif_rx_fence_t fences[PORT_COUNT];
static const canif_route_t routes[PORT_COUNT] = {
    {.channel = 0, .mask = CAN_MSK_IDE | CAN_MSK_RTR,
     .receive = receive, .rx_fence = &fences[0]},
    {.channel = 1, .mask = CAN_MSK_IDE | CAN_MSK_RTR,
     .receive = receive, .rx_fence = &fences[1]},
};

static uint32_t observed_generation[PORT_COUNT];
static bool port_gap[PORT_COUNT];
static uint32_t rx_now_ms;
static bool ready;
static bool permit_gap;
static bool lamp_seen;
static bool rgb_seen;

void comm_reset(void)
{
    ready = false;
    permit_gap = false;
    lamp_seen = false;
    rgb_seen = false;
    rx_now_ms = 0;
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        observed_generation[i] = 0;
        port_gap[i] = false;
    }
}

rte_port_state_t comm_port_state(unsigned channel)
{
    if (!ready || channel >= PORT_COUNT)
        return RTE_PORT_STATE_UNREADY;

    const canif_channel_t *port = &ports[channel];
    if (port->status_error)
        return RTE_PORT_STATE_STATUS_ERROR;
    if (port->bus_off)
        return RTE_PORT_STATE_BUS_OFF;
    return RTE_PORT_STATE_ONLINE;
}

static DbcComm_TxResult send_frame(DbcComm_CanNodeType node,
                                   const can_msg_t *msg, bool latest)
{
    canif_tx_result_t result;
    if (latest)
        result = canif_send_latest(node, msg);
    else
        result = canif_send(node, msg);

    switch (result) {
    case CANIF_TX_ACCEPTED: return DBC_TX_ACCEPTED;
    case CANIF_TX_BUSY:     return DBC_TX_BUSY;
    case CANIF_TX_OFFLINE:  return DBC_TX_OFFLINE;
    default:               return DBC_TX_INVALID;
    }
}

static void observe_permit(void)
{
    app_authority_permit_t permit;
    bool valid = app_signal_read_authority_permit(&permit, NULL);
    if (!valid || permit != RTE_AUTHORITY_ALLOW)
        permit_gap = true;
}

static void observe_ports(void)
{
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        uint32_t generation = ports[i].bus_off_generation;
        if (generation != observed_generation[i])
            port_gap[i] = true;
        observed_generation[i] = generation;

        if (comm_port_state(i) != RTE_PORT_STATE_ONLINE)
            port_gap[i] = true;
    }
    if (port_gap[1])
        permit_gap = true;
}

/*
 * Invalidate the node even if the driver recovers before the next poll.
 * The fence rejects already-queued frames; it cannot cancel frames still
 * owned by the hardware. Only a subsequent accepted RX refreshes the RTE.
 */
static void refresh_rx(unsigned channel)
{
    DbcComm_CanNodeType node = (DbcComm_CanNodeType)channel;
    if (port_gap[channel]) {
        dbc_bind_enable_rx(node, false);
        port_gap[channel] = false;
    }
    if (comm_port_state(channel) != RTE_PORT_STATE_ONLINE)
        return;
    if (dbc_bind_rx_enabled(node))
        return;
    if (canif_rx_fence_arm(channel, &fences[channel]))
        dbc_bind_enable_rx(node, true);
}

bool comm_init(void)
{
    if (!dbc_bind_init(send_frame, NULL))
        return false;

    /* Bindings must be valid before irreversible CanIf registration. */
    if (canif_init(ports, PORT_COUNT, routes, PORT_COUNT) != 0)
        return false;

    ready = true;
    for (unsigned i = 0; i < PORT_COUNT; ++i)
        observed_generation[i] = ports[i].bus_off_generation;

    observe_ports();
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        refresh_rx(i);
        dbc_bind_enable_tx((DbcComm_CanNodeType)i, true);
    }
    return true;
}

static void receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms)
{
    if (!ready || channel >= PORT_COUNT)
        return;
    if (comm_port_state(channel) != RTE_PORT_STATE_ONLINE)
        return;
    DbcComm_CanNodeType node = (DbcComm_CanNodeType)channel;
    if (!dbc_bind_rx_enabled(node))
        return;

    uint32_t age_ms = rx_now_ms - received_ms;
    /* ISR 可能在前台取时后入队，这类新帧按 0 ms 处理。 */
    if (age_ms > INT32_MAX)
        age_ms = 0;

    if (!dbc_bind_receive_timed(node, msg, age_ms, received_ms))
        return;

    /* The generated binding already checked ID, IDE, DLC and all ranges.
     * Explicit history bits survive invalidation and generation wrap.
     */
    if (channel == 0) {
        if (msg->id == DBC_GENERATED_CAN0_LAMP_COMMAND_FRAME_ID)
            lamp_seen = true;
        return;
    }
    if (msg->id == DBC_GENERATED_CAN1_RGB_COMMAND_FRAME_ID)
        rgb_seen = true;
    if (msg->id == DBC_GENERATED_CAN1_REMOTE_AUTHORITY_FRAME_ID)
        observe_permit(); /* DENY -> ALLOW in the same dispatch must leave a gap. */
}

void comm_rx_run(uint32_t now_ms, uint32_t elapsed_ms)
{
    if (!ready)
        return;
    rx_now_ms = now_ms;

    /* Both timeout and port invalidation must precede dispatch.
     * A zero-time iteration consumes cached/sticky faults and dispatches;
     * only a new millisecond samples the controller again.
     */
    if (elapsed_ms > 0U)
        canif_status_run();
    observe_ports();
    for (unsigned i = 0; i < PORT_COUNT; ++i)
        refresh_rx(i);
    dbc_bind_rx_elapsed(elapsed_ms);
    observe_permit();
    canif_rx_run();
}

void comm_tx_run(uint32_t elapsed_ms)
{
    if (!ready)
        return;
    dbc_bind_tx_elapsed(elapsed_ms);
    canif_tx_run();
    observe_ports();
}

void comm_enter_remote(void)
{
    permit_gap = true;
    if (!ready)
        return;

    /* Fence both nodes so pre-transition frames cannot become remote inputs. */
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        port_gap[i] = true;
        refresh_rx(i);
    }
}

bool comm_take_permit_gap(void)
{
    bool gap = permit_gap;
    permit_gap = false;
    return gap;
}

bool comm_lamp_seen(void)
{
    return lamp_seen;
}

bool comm_rgb_seen(void)
{
    return rgb_seen;
}

bool comm_event_send(void)
{
    if (!ready)
        return false;
    return can0_button_event_send();
}

