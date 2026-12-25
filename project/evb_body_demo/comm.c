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
 * Managed preset: RX -> CanSM prepare -> business gate -> DBC -> dispatch;
 * APP decision -> comm_finalize -> CanSM finalize -> business gate -> output/publish.
 * CanSM owns lifecycle, ComM owns requests, this adapter owns DBC eligibility.
 */

#include "comm.h"
#include "app_signals.h"
#include "canif.h"
#include "dbc_bindings.h"
#if CONFIG_CAN_MANAGED == 1
#include "ulp/com_m.h"
#include "ulp/can_sm.h"
#endif
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
#include <stdio.h>
#endif

enum { PORT_COUNT = 2 };

static void receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms);

static canif_channel_t ports[PORT_COUNT] = {
#if CONFIG_CAN_MANAGED == 1
    {.bus = &can0, .channel = 0, .owner = CANIF_MANAGED},
    {.bus = &can1, .channel = 1, .owner = CANIF_MANAGED},
#else
    {.bus = &can0, .channel = 0},
    {.bus = &can1, .channel = 1},
#endif
};

static canif_rx_fence_t fences[PORT_COUNT];
static const canif_route_t routes[PORT_COUNT] = {
    {.channel = 0, .mask = CAN_MSK_IDE | CAN_MSK_RTR,
     .receive = receive, .rx_fence = &fences[0]},
    {.channel = 1, .mask = CAN_MSK_IDE | CAN_MSK_RTR,
     .receive = receive, .rx_fence = &fences[1]},
};

#if CONFIG_CAN_MANAGED == 1
/* One static product table per module, identical channel/bus set.
 * 100 ms is an A1 Host transaction limit, not a measured EVB stop time. */
static const com_m_cfg_t requests[PORT_COUNT] = {
    {.channel = 0, .bus = &can0}, {.channel = 1, .bus = &can1},
};
static const can_sm_cfg_t lifecycle[PORT_COUNT] = {
    {.channel = 0, .bus = &can0, .can_cfg = CAN_CFG_DEF, .stop_budget_ms = 100U},
    {.channel = 1, .bus = &can1, .can_cfg = CAN_CFG_DEF, .stop_budget_ms = 100U},
};
static com_m_port_t users[PORT_COUNT];
static can_sm_port_t channels[PORT_COUNT];
static unsigned off_groups;
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
static unsigned probe_available, probe_fault;
#endif
#else
static uint32_t observed_generation[PORT_COUNT];
#endif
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
#if CONFIG_CAN_MANAGED == 1
    off_groups = 0U;
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
    probe_available = 0U;
    probe_fault = 0U;
#endif
#endif
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
#if CONFIG_CAN_MANAGED != 1
        observed_generation[i] = 0;
#endif
        port_gap[i] = false;
    }
}

rte_port_state_t comm_port_state(unsigned channel)
{
    if (!ready || channel >= PORT_COUNT)
        return RTE_PORT_STATE_UNREADY;

#if CONFIG_CAN_MANAGED == 1
    canif_managed_obs_t obs;
    if (canif_managed_observe(channel, &obs) != 0 || !obs.observable)
        return RTE_PORT_STATE_UNREADY;
    if (!obs.status_known)
        return RTE_PORT_STATE_STATUS_ERROR;
    if (obs.state >= CAN_NODE_BUS_OFF)
        return RTE_PORT_STATE_BUS_OFF;
    return RTE_PORT_STATE_ONLINE;
#else
    const canif_channel_t *port = &ports[channel];
    if (port->status_error)
        return RTE_PORT_STATE_STATUS_ERROR;
    if (port->bus_off)
        return RTE_PORT_STATE_BUS_OFF;
    return RTE_PORT_STATE_ONLINE;
#endif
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

#if CONFIG_CAN_MANAGED == 1
static bool business_open(unsigned channel)
{
    com_m_view_t request;
    can_sm_view_t actual;
    if (com_m_get(channel, &request) != 0 || can_sm_get(channel, &actual) != 0)
        return false;
    if (!request.requested || !request.allowed)
        return false;
    return actual.epoch_valid && actual.gate == CANIF_GATE_FULL;
}

static void managed_invalidate(unsigned channel)
{
    DbcComm_CanNodeType node = (DbcComm_CanNodeType)channel;
    if (dbc_bind_rx_enabled(node)) {
        dbc_bind_enable_rx(node, false);
        off_groups |= COMM_LAMP_GROUP;
        if (channel == 1) {
            off_groups |= COMM_RGB_GROUP;
            permit_gap = true;
        }
    }
    dbc_bind_enable_tx(node, false);
}

#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
/* Each real probe port reports initial admission and first fault at most once.
 * There are no periodic or interrupt prints and no additional hardware sample. */
static void probe_report(unsigned channel)
{
    unsigned bit = 1U << channel;
    if ((probe_available & bit) != 0U && (probe_fault & bit) != 0U)
        return;
    can_sm_view_t view;
    canif_managed_obs_t obs;
    if (can_sm_get(channel, &view) != 0 || canif_managed_observe(channel, &obs) != 0)
        return;
    unsigned *reported;
    if (view.phase == CAN_SM_AVAILABLE)
        reported = &probe_available;
    else if (view.phase == CAN_SM_FAULT_UNKNOWN)
        reported = &probe_fault;
    else
        return;
    if ((*reported & bit) != 0U)
        return;
    *reported |= bit;
    printf("A2 ch=%u phase=%u reason=%u gate=%u epoch=%lu valid=%u status_known=%u state=%u generation=%lu\n",
           channel, (unsigned)view.phase, (unsigned)view.reason, (unsigned)view.gate,
           (unsigned long)view.epoch, (unsigned)view.epoch_valid, (unsigned)obs.status_known,
           (unsigned)obs.state, (unsigned long)obs.bus_off_generation);
}
#endif

static void managed_sync(unsigned channel)
{
    DbcComm_CanNodeType node = (DbcComm_CanNodeType)channel;
    if (!business_open(channel)) {
        managed_invalidate(channel);
        return;
    }
    if (port_gap[channel]) {
        dbc_bind_enable_rx(node, false);
        port_gap[channel] = false;
    }
    if (!dbc_bind_rx_enabled(node)) {
        if (!canif_rx_fence_arm(channel, &fences[channel]))
            return;
        dbc_bind_enable_rx(node, true);
    }
    dbc_bind_enable_tx(node, true);
}

static void managed_prepare(uint32_t now_ms)
{
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        com_m_view_t request;
        if (com_m_get(i, &request) == 0)
            (void)can_sm_prepare(i, now_ms, request.requested, request.allowed);
        managed_sync(i);
    }
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
    /* Preserve the business gate order before low-frequency bench diagnostics. */
    for (unsigned i = 0; i < PORT_COUNT; ++i)
        probe_report(i);
#endif
}

unsigned comm_finalize(uint32_t now_ms)
{
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        com_m_view_t request;
        if (ready && com_m_get(i, &request) == 0) {
            (void)can_sm_finalize(i, now_ms, request.requested, request.allowed, false);
            managed_sync(i);
        }
    }
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
    if (ready) {
        for (unsigned i = 0; i < PORT_COUNT; ++i)
            probe_report(i);
    }
#endif
    unsigned groups = off_groups;
    off_groups = 0U;
    return groups;
}
#else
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
#endif

bool comm_init(void)
{
    if (!dbc_bind_init(send_frame, NULL))
        return false;

#if CONFIG_CAN_MANAGED == 1
    /* All managed ports bind statically; no CAN hardware is touched by initialization. */
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        DbcComm_CanNodeType node = (DbcComm_CanNodeType)i;
        dbc_bind_enable_rx(node, false);
        dbc_bind_enable_tx(node, false);
        if (requests[i].channel != lifecycle[i].channel || requests[i].bus != lifecycle[i].bus)
            return false;
        if (ports[i].channel != lifecycle[i].channel || ports[i].bus != lifecycle[i].bus)
            return false;
    }
    if (canif_bind_managed(ports, PORT_COUNT, routes, PORT_COUNT) != 0)
        return false;
    if (com_m_init(requests, users, PORT_COUNT) != 0)
        return false;
    if (can_sm_init(lifecycle, channels, PORT_COUNT) != 0)
        return false;
#if CONFIG_EVB_BODY_DEMO_COLD_PROBE == 1
    /* This dedicated bench preset is the only automatic test request source.
     * Static binding has succeeded; the next foreground pass performs START. */
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        if (com_m_allow(i, true) != 0)
            return false;
        if (com_m_request(i, COM_M_USER_APP, true) != 0)
            return false;
    }
#endif
    ready = true;
#else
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
#endif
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
#if CONFIG_CAN_MANAGED == 1
    managed_prepare(now_ms);
#else
    observe_ports();
    for (unsigned i = 0; i < PORT_COUNT; ++i)
        refresh_rx(i);
#endif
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
#if CONFIG_CAN_MANAGED != 1
    observe_ports();
#endif
}

void comm_enter_remote(void)
{
    permit_gap = true;
    if (!ready)
        return;

    /* Fence both nodes so pre-transition frames cannot become remote inputs. */
    for (unsigned i = 0; i < PORT_COUNT; ++i) {
        port_gap[i] = true;
#if CONFIG_CAN_MANAGED == 1
        managed_sync(i);
#else
        refresh_rx(i);
#endif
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

