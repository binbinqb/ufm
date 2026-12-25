/**
 * @file    canif_managed.c
 * @brief   Exercise managed CanIf A0 contracts with simulated drivers.
 * @details This test replaces only the controller IOCTL, status, TX and clock.
 *          Queues, routing, gating and diagnostics run the actual UFM sources.
 * @par File type
 * Host regression fixture.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */

/*
 * Each process binds one static table. Controller callbacks model ISR ingress;
 * canif_status_run / canif_rx_run / canif_tx_run exercise the foreground.
 */

#include <assert.h>
#include <stdarg.h>
#include <string.h>
#include "canif.h"

typedef struct {
    can_rx_handler_t callback;
    can_status_t status;
    bool install_error;
    bool install_before_error;
    bool remove_error;
    bool status_error;
    unsigned installs;
    unsigned removes;
    unsigned polls;
    unsigned send_attempts;
    unsigned submissions;
    int send_result;
    unsigned received;
    uint32_t last_stamp;
    uint8_t last_byte;
} fake_port_t;

static fake_port_t fake[3];
static uint32_t tick_ms;
static unsigned tx_failures;
static canif_rx_fence_t explicit_fence;

uint32_t time_now_ms(void)
{
    return tick_ms;
}

static int configure_rx(fake_port_t *port, can_rx_handler_t callback)
{
    if (callback) {
        ++port->installs;
        if (!port->install_error || port->install_before_error)
            port->callback = callback;
        if (port->install_error)
            return -1;
        return 0;
    }

    ++port->removes;
    if (port->remove_error)
        return -1;
    port->callback = NULL;
    return 0;
}

static int sample_status(fake_port_t *port, can_status_t *status)
{
    ++port->polls;
    if (port->status_error)
        return -1;
    *status = port->status;
    return 0;
}

static int submit(fake_port_t *port, const can_msg_t *msg)
{
    assert(msg->dlc == 1U);
    ++port->send_attempts;
    if (port->send_result == CAN_SEND_OK)
        ++port->submissions;
    return port->send_result;
}

#define DEFINE_CONTROLLER(index) \
    static int ioctl_##index(int cmd, ...) \
    { \
        assert(cmd == CAN_IOCTL_ISR_RX0); \
        va_list args; \
        va_start(args, cmd); \
        can_rx_handler_t callback = va_arg(args, can_rx_handler_t); \
        va_end(args); \
        return configure_rx(&fake[index], callback); \
    } \
    static int status_##index(can_status_t *status) \
    { \
        return sample_status(&fake[index], status); \
    } \
    static int send_##index(const can_msg_t *msg) \
    { \
        return submit(&fake[index], msg); \
    }

DEFINE_CONTROLLER(0)
DEFINE_CONTROLLER(1)
DEFINE_CONTROLLER(2)

static const can_bus_t bus[] = {
    {.ioctl = ioctl_0, .send = send_0, .status = status_0},
    {.ioctl = ioctl_1, .send = send_1, .status = status_1},
    {.ioctl = ioctl_2, .send = send_2, .status = status_2}
};

static void tx_failed(const can_msg_t *msg)
{
    assert(msg->id == 0x123U && msg->dlc == 1U);
    ++tx_failures;
}

static void route_rx(unsigned channel, const can_msg_t *msg, uint32_t stamp_ms)
{
    assert(channel < 3U && msg->dlc == 1U);
    fake[channel].last_stamp = stamp_ms;
    fake[channel].last_byte = msg->data[0];
    ++fake[channel].received;
}

static const canif_route_t routes[] = {
    {.channel = 0, .cid = 0x120U, .mask = CAN_MSK_SID | CAN_MSK_IDE | CAN_MSK_RTR,
     .receive = route_rx, .rx_fence = &explicit_fence},
    {.channel = 0, .cid = 0x121U, .mask = CAN_MSK_SID | CAN_MSK_IDE | CAN_MSK_RTR,
     .receive = route_rx},
    {.channel = 1, .receive = route_rx},
    {.channel = 2, .receive = route_rx}
};
#define ROUTE_COUNT (sizeof(routes) / sizeof(routes[0]))

static canif_channel_t ports[] = {
    {.bus = &bus[0], .channel = 0, .owner = CANIF_MANAGED, .tx_failed = tx_failed},
    {.bus = &bus[1], .channel = 1, .owner = CANIF_MANAGED},
    {.bus = &bus[2], .channel = 2, .owner = CANIF_MANAGED}
};

static const can_msg_t request = {.id = 0x123U, .dlc = 1U, .data = {0xAAU}};

static void receive(unsigned channel, uint32_t id, uint8_t dlc, uint8_t value)
{
    can_msg_t msg = {.id = id, .dlc = dlc, .data = {value}};
    assert(fake[channel].callback);
    fake[channel].callback(&bus[channel], &msg);
}

static canif_managed_obs_t observe(unsigned channel)
{
    canif_managed_obs_t observation;
    assert(canif_managed_observe(channel, &observation) == 0);
    return observation;
}

static void bind_managed(void)
{
    assert(canif_bind_managed(ports, 3, routes, ROUTE_COUNT) == 0);
}

static void open_port(unsigned channel, uint32_t token)
{
    assert(canif_managed_set_observable(channel, true) == 0);
    assert(canif_managed_attach(channel) == 0);
    /* This fixture has no hardware mailboxes or concurrent old producer. */
    assert(canif_managed_open_epoch(channel, token, fake[channel].status.bus_off_generation) == 0);
}

static void test_cold_bind(void)
{
    const canif_route_t missing = {.channel = 3, .receive = route_rx};
    assert(canif_bind_managed(ports, 3, &missing, 1) < 0);
    ports[1].channel = 0;
    assert(canif_bind_managed(ports, 3, routes, ROUTE_COUNT) < 0);
    ports[1].channel = 1;
    ports[1].bus = ports[0].bus;
    assert(canif_bind_managed(ports, 3, routes, ROUTE_COUNT) < 0);
    ports[1].bus = &bus[1];
    const canif_route_t shared_fence[] = {
        {.channel = 0, .receive = route_rx, .rx_fence = &explicit_fence},
        {.channel = 1, .receive = route_rx, .rx_fence = &explicit_fence}
    };
    assert(canif_bind_managed(ports, 3, shared_fence, 2) < 0);

    bind_managed();
    canif_status_run();
    canif_rx_run();
    canif_tx_run();
    for (unsigned ch = 0; ch < 3U; ++ch) {
        assert(canif_find(&bus[ch]) == &ports[ch]);
        assert(!fake[ch].installs && !fake[ch].polls && !fake[ch].send_attempts);
        canif_managed_obs_t view = observe(ch);
        assert(view.gate == CANIF_GATE_CLOSED && view.attached == CANIF_DETACHED);
        assert(!view.observable && !view.status_known && !view.epoch_valid);
        assert(!view.rx_pending && !view.rx_loss && !view.tx_pending && !view.faults);
    }
    canif_managed_obs_t unchanged = {.epoch = 88U};
    uint32_t faults = 72U;
    assert(canif_managed_observe(3, &unchanged) < 0 && unchanged.epoch == 88U);
    assert(canif_managed_take_fault(3, &faults) < 0 && faults == 72U);
    assert(canif_managed_attach(0) < 0);
    assert(canif_managed_open_epoch(0, 1, 0) < 0);
    assert(canif_managed_set_gate(0, CANIF_GATE_FULL) < 0);
    assert(canif_send(0, &request) == CANIF_TX_OFFLINE);
    assert(fake[0].installs == 0U && fake[0].polls == 0U);
}

static void test_mixed_healthy(void)
{
    ports[1].owner = CANIF_UNMANAGED;
    bind_managed();
    assert(fake[1].installs == 1U && fake[1].callback);
    assert(fake[0].installs == 0U && fake[2].installs == 0U);
    canif_status_run();
    assert(fake[0].polls == 0U && fake[2].polls == 0U);
    assert(canif_managed_attach(1) < 0);
    receive(1, 0x120U, 1, 19);
    assert(canif_send_latest(1, &request) == CANIF_TX_ACCEPTED);
    canif_rx_run();
    canif_tx_run();
    assert(fake[1].received == 1U && fake[1].submissions == 1U);
    assert(fake[0].received == 0U && fake[0].submissions == 0U);
}

static void test_mixed_clean_rollback(void)
{
    ports[0].owner = CANIF_UNMANAGED;
    ports[2].owner = CANIF_UNMANAGED;
    fake[2].install_error = true;
    fake[2].install_before_error = true;
    assert(canif_bind_managed(ports, 3, routes, ROUTE_COUNT) < 0);
    assert(!fake[0].callback && !fake[1].callback && !fake[2].callback);
    assert(fake[0].removes == 1U && fake[2].removes == 1U);
    assert(canif_find(&bus[0]) == NULL && canif_find(&bus[1]) == NULL);
    fake[2].install_error = false;
    bind_managed();
    assert(fake[0].callback && !fake[1].callback && fake[2].callback);
}

static void test_mixed_rollback(void)
{
    ports[0].owner = CANIF_UNMANAGED;
    ports[2].owner = CANIF_UNMANAGED;
    fake[2].install_error = true;
    fake[2].install_before_error = true;
    fake[0].remove_error = true;
    assert(canif_bind_managed(ports, 3, routes, ROUTE_COUNT) < 0);
    assert(fake[0].installs == 1U && fake[0].removes == 1U && fake[0].callback);
    assert(fake[1].installs == 0U && !fake[1].callback);
    assert(fake[2].installs == 1U && fake[2].removes == 1U && !fake[2].callback);
    assert(canif_find(&bus[0]) == &ports[0]);
    canif_managed_obs_t view = observe(0);
    assert(view.attached == CANIF_ATTACH_UNKNOWN && view.gate == CANIF_GATE_CLOSED);
    receive(0, 0x120U, 1, 9);
    canif_status_run();
    canif_rx_run();
    canif_tx_run();
    assert(fake[0].received == 0U && !observe(0).rx_pending);
    assert(!fake[0].polls && !fake[1].polls && !fake[2].polls);
    assert(canif_send(0, &request) == CANIF_TX_OFFLINE);
    assert(canif_bind_managed(ports, 3, routes, ROUTE_COUNT) < 0);
    assert(canif_init(ports, 3, routes, ROUTE_COUNT) < 0);
}

static void test_attach_and_detach(void)
{
    bind_managed();
    assert(canif_managed_set_observable(0, true) == 0);
    fake[0].install_error = true;
    fake[0].install_before_error = true;
    assert(canif_managed_attach(0) < 0);
    canif_managed_obs_t view = observe(0);
    assert(view.observable && view.attached == CANIF_DETACHED && !fake[0].callback);
    assert(fake[0].installs == 1U && fake[0].removes == 1U);

    fake[0].install_error = false;
    assert(canif_managed_attach(0) == 0 && fake[0].callback);
    can_rx_handler_t retired = fake[0].callback;
    assert(canif_managed_set_observable(0, false) < 0);
    receive(0, 0x120U, 1, 8);
    assert(!observe(0).rx_pending);
    assert(canif_managed_open_epoch(0, 1, 0) == 0);
    assert(canif_managed_detach(0) < 0);
    assert(canif_managed_set_gate(0, CANIF_GATE_CLOSED) == 0);
    assert(canif_managed_detach(0) == 0 && !fake[0].callback);
    assert(canif_managed_set_observable(0, false) == 0);
    const unsigned polls = fake[0].polls;
    canif_status_run();
    assert(fake[0].polls == polls && !observe(0).status_known);
    can_msg_t stale = {.id = 0x120U, .dlc = 1U, .data = {9}};
    retired(&bus[0], &stale);
    canif_rx_run();
    assert(!observe(0).rx_pending && fake[0].received == 0U);

    assert(canif_managed_set_observable(1, true) == 0);
    fake[1].install_error = true;
    fake[1].install_before_error = true;
    fake[1].remove_error = true;
    assert(canif_managed_attach(1) < 0 && fake[1].callback);
    assert(observe(1).attached == CANIF_ATTACH_UNKNOWN);
    assert(canif_managed_open_epoch(1, 1, 0) < 0);
    receive(1, 0x120U, 1, 10);
    canif_rx_run();
    assert(!observe(1).rx_pending && fake[1].received == 0U);

    open_port(2, 12);
    assert(canif_send(2, &request) == CANIF_TX_ACCEPTED);
    canif_tx_run();
    assert(fake[2].submissions == 1U && observe(2).epoch_valid);
    assert(canif_managed_set_gate(2, CANIF_GATE_CLOSED) == 0);
    fake[2].remove_error = true;
    assert(canif_managed_detach(2) < 0);
    assert(observe(2).attached == CANIF_ATTACH_UNKNOWN);
    receive(2, 0x120U, 1, 11);
    assert(!observe(2).rx_pending);
}

static void test_gates_and_fences(void)
{
    bind_managed();
    open_port(0, 0);
    assert(observe(0).epoch_valid && observe(0).epoch == 0U);

    receive(0, 0x120U, 9, 99);
    assert(!observe(0).rx_pending && !observe(0).rx_loss);
    receive(0, 0x120U, 1, 20);
    assert(observe(0).rx_pending);
    assert(canif_rx_fence_arm(0, &explicit_fence));
    canif_rx_run();
    assert(fake[0].received == 0U && !observe(0).rx_pending);
    receive(0, 0x120U, 1, 21);
    canif_rx_run();
    assert(fake[0].received == 1U && fake[0].last_stamp == 0U && fake[0].last_byte == 21U);

    fake[0].send_result = CAN_SEND_BUSY;
    assert(canif_send(0, &request) == CANIF_TX_ACCEPTED);
    assert(canif_send_latest(0, &request) == CANIF_TX_ACCEPTED);
    canif_tx_run();
    assert(observe(0).tx_pending == 2U && fake[0].send_attempts == 1U);
    assert(canif_managed_set_gate(0, CANIF_GATE_RX_ONLY) == 0);
    canif_managed_obs_t view = observe(0);
    assert(view.gate == CANIF_GATE_RX_ONLY && view.epoch_valid && view.epoch == 0U);
    assert(view.tx_pending == 0U && view.tx_discarded == 2U && tx_failures == 0U);
    assert(canif_send(0, &request) == CANIF_TX_OFFLINE);
    assert(canif_send_latest(0, &request) == CANIF_TX_OFFLINE);
    canif_tx_run();
    assert(fake[0].send_attempts == 1U && observe(0).tx_discarded == 2U);
    tick_ms = 8;
    receive(0, 0x121U, 1, 22);
    canif_rx_run();
    assert(fake[0].received == 2U && fake[0].last_stamp == 8U);

    fake[0].status.state = CAN_NODE_ERROR_PASSIVE;
    assert(canif_managed_set_gate(0, CANIF_GATE_FULL) < 0);
    assert(observe(0).gate == CANIF_GATE_RX_ONLY && observe(0).epoch_valid);
    fake[0].status.state = CAN_NODE_ERROR_ACTIVE;
    assert(canif_managed_set_gate(0, CANIF_GATE_FULL) == 0);
    assert(observe(0).epoch_valid && observe(0).epoch == 0U);

    receive(0, 0x121U, 1, 23);
    assert(canif_managed_set_gate(0, CANIF_GATE_CLOSED) == 0);
    assert(!observe(0).epoch_valid);
    receive(0, 0x120U, 1, 24);
    assert(canif_managed_set_gate(0, CANIF_GATE_FULL) < 0);
    uint32_t faults;
    assert(canif_managed_take_fault(0, &faults) == 0 && faults == 0U);
    assert(canif_managed_set_gate(0, CANIF_GATE_FULL) < 0);
    /* Only software frames remain; the fake has no old hardware obligations. */
    assert(canif_managed_open_epoch(0, 1, 0) == 0);
    canif_rx_run();
    assert(fake[0].received == 2U && !observe(0).rx_pending);

    for (unsigned i = 0; i < CONFIG_CANIF_RX_QUEUE_SIZE; ++i)
        receive(0, 0x121U, 1, (uint8_t)i);
    assert(observe(0).rx_pending && !observe(0).rx_loss);
    receive(0, 0x121U, 1, 99);
    view = observe(0);
    assert(view.rx_loss && view.rx_queue_loss && !view.rx_hardware_loss);
    canif_rx_run();
    assert(fake[0].received == 2U + CONFIG_CANIF_RX_QUEUE_SIZE);
    assert(fake[0].last_byte == CONFIG_CANIF_RX_QUEUE_SIZE - 1U);
    assert(!observe(0).rx_pending && observe(0).rx_loss);
}

static void test_open_qualification(void)
{
    bind_managed();
    fake[0].status.bus_off_generation = 7;
    assert(canif_managed_set_observable(0, true) == 0);
    fake[0].status_error = true;
    assert(canif_managed_attach(0) < 0 && !fake[0].installs);
    assert(observe(0).faults & CANIF_FAULT_STATUS);
    uint32_t faults;
    assert(canif_managed_take_fault(0, &faults) == 0 && (faults & CANIF_FAULT_STATUS));
    fake[0].status_error = false;
    assert(canif_managed_attach(0) == 0);
    fake[0].status.state = CAN_NODE_ERROR_PASSIVE;
    assert(canif_managed_open_epoch(0, UINT32_MAX, 7) < 0);
    assert(observe(0).faults == 0U && !observe(0).epoch_valid);

    /* Attach saw generation 7; a completed short Bus-Off raced opening. */
    fake[0].status.state = CAN_NODE_ERROR_ACTIVE;
    fake[0].status.bus_off_generation = 8;
    assert(canif_managed_open_epoch(0, UINT32_MAX, 7) < 0);
    assert(observe(0).faults & CANIF_FAULT_GEN_GAP);
    receive(0, 0x120U, 1, 15);
    assert(!observe(0).rx_pending);
    assert(canif_managed_take_fault(0, &faults) == 0 && (faults & CANIF_FAULT_GEN_GAP));
    assert(canif_managed_open_epoch(0, UINT32_MAX, 7) < 0);
    /* Sticky acknowledgement is not isolation. The model has no old producer or mailbox. */
    assert(canif_managed_open_epoch(0, UINT32_MAX, 8) == 0);
    assert(observe(0).epoch_valid && observe(0).epoch == UINT32_MAX);
    assert(canif_managed_set_gate(0, CANIF_GATE_CLOSED) == 0);
    assert(canif_managed_open_epoch(0, UINT32_MAX, 8) < 0);
    assert(canif_managed_open_epoch(0, 0, 8) == 0);
    assert(observe(0).epoch_valid && observe(0).epoch == 0U);
}

static void test_status_and_faults(void)
{
    bind_managed();
    fake[0].status.bus_off_generation = UINT32_MAX;
    assert(canif_managed_set_observable(0, true) == 0);
    assert(canif_managed_attach(0) == 0);
    fake[0].status.state = CAN_NODE_ERROR_PASSIVE;
    assert(canif_managed_open_epoch(0, 1, UINT32_MAX) < 0);
    fake[0].status.state = CAN_NODE_ERROR_ACTIVE;
    assert(canif_managed_open_epoch(0, 1, UINT32_MAX) == 0);
    open_port(1, 1);

    const unsigned polls = fake[0].polls;
    assert(observe(0).status_known && observe(0).epoch_valid);
    canif_tx_run();
    assert(fake[0].polls == polls);
    fake[0].status.state = CAN_NODE_ERROR_PASSIVE;
    canif_status_run();
    assert(observe(0).state == CAN_NODE_ERROR_PASSIVE && observe(0).epoch_valid);
    assert(observe(0).faults == 0U && !ports[0].bus_off);

    fake[0].send_result = CAN_SEND_ERROR;
    assert(canif_send(0, &request) == CANIF_TX_ACCEPTED);
    canif_tx_run();
    assert(fake[0].send_attempts == 1U && tx_failures == 1U);
    assert(observe(0).epoch_valid && observe(0).faults == 0U && !ports[0].bus_off);

    /* Counter wrap while currently ACTIVE is still a bus lifetime discontinuity. */
    fake[0].status.state = CAN_NODE_ERROR_ACTIVE;
    fake[0].status.bus_off_generation = 0;
    assert(canif_send(0, &request) == CANIF_TX_ACCEPTED);
    canif_tx_run();
    canif_managed_obs_t view = observe(0);
    assert(view.gate == CANIF_GATE_CLOSED && !view.epoch_valid && view.status_known);
    assert(view.faults & CANIF_FAULT_GEN_GAP);
    assert(view.tx_discarded == 1U && view.tx_pending == 0U && fake[0].send_attempts == 1U);
    receive(0, 0x120U, 1, 12);
    assert(!observe(0).rx_pending);

    canif_status_run();
    assert(observe(0).faults & CANIF_FAULT_GEN_GAP);
    assert(canif_managed_open_epoch(0, 2, 0) < 0);
    uint32_t faults;
    assert(canif_managed_take_fault(0, &faults) == 0 && (faults & CANIF_FAULT_GEN_GAP));
    assert(observe(0).faults == 0U && !observe(0).epoch_valid);
    /* Opening also relies on this model having no old producer or HW mailbox. */
    assert(canif_managed_open_epoch(0, 2, 0) == 0);

    fake[0].status.events = CAN_ERR_OVERFLOW;
    canif_status_run();
    view = observe(0);
    assert(view.rx_loss && !view.rx_queue_loss && view.rx_hardware_loss);
    fake[0].status_error = true;
    assert(canif_send(0, &request) == CANIF_TX_ACCEPTED);
    assert(canif_send(1, &request) == CANIF_TX_ACCEPTED);
    canif_tx_run();
    view = observe(0);
    assert(view.gate == CANIF_GATE_CLOSED && !view.epoch_valid && !view.status_known);
    assert(view.faults & CANIF_FAULT_STATUS);
    assert(fake[0].send_attempts == 1U && fake[1].submissions == 1U);
    assert(observe(1).epoch_valid && observe(1).faults == 0U);

    fake[1].status.state = CAN_NODE_BUS_OFF;
    canif_status_run();
    view = observe(1);
    assert(view.faults & CANIF_FAULT_BUS_OFF);
    assert(!view.epoch_valid && view.gate == CANIF_GATE_CLOSED);
    assert(canif_send(1, &request) == CANIF_TX_OFFLINE);
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } cases[] = {
        {"cold-bind", test_cold_bind},
        {"mixed-healthy", test_mixed_healthy},
        {"mixed-clean-rollback", test_mixed_clean_rollback},
        {"mixed-rollback", test_mixed_rollback},
        {"attach-detach", test_attach_and_detach},
        {"gates-fences", test_gates_and_fences},
        {"open-qualification", test_open_qualification},
        {"status-faults", test_status_and_faults}
    };

    assert(argc == 2);
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (strcmp(argv[1], cases[i].name) != 0)
            continue;
        cases[i].run();
        return 0;
    }
    return 1;
}
