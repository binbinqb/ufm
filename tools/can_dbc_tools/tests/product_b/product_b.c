/* Product B is a Host fixture. Only board IO and time are simulated. */
#include "canif_cfg.h"
#include "comm.h"
#include "app_signals.h"
#include <assert.h>
#include <stdarg.h>

enum { COMMAND_ID = 0x315, FEEDBACK_ID = 0x316, TIMEOUT_MS = 80 };
static uint32_t now_ms;
static can_rx_handler_t receive_irq[2];
static unsigned diag_count, feedback_count;
static can_msg_t feedback;
static bool output_request, output_pin, output_blocked;
static unsigned adc_mv = 1250;

static int bind_irq(can_rx_handler_t *irq, int cmd, va_list args)
{
    assert(cmd == CAN_IOCTL_ISR_RX0);
    *irq = va_arg(args, can_rx_handler_t);
    return 0;
}

static int install0(int cmd, ...)
{
    va_list args;
    va_start(args, cmd);
    int rc = bind_irq(&receive_irq[0], cmd, args);
    va_end(args);
    return rc;
}

static int install3(int cmd, ...)
{
    va_list args;
    va_start(args, cmd);
    int rc = bind_irq(&receive_irq[1], cmd, args);
    va_end(args);
    return rc;
}

static int bus_status(can_status_t *status)
{
    status->bus_off_generation = 0;
    status->state = CAN_NODE_ERROR_ACTIVE;
    return 0;
}

static int send0(const can_msg_t *msg)
{
    assert(msg->id == DIAG_RESP && msg->dlc == 8 && !msg->ide && !msg->rtr);
    assert(msg->data[0] == 6 && msg->data[1] == 0x50 && msg->data[2] == 1);
    ++diag_count;
    return CAN_SEND_OK;
}

static int send3(const can_msg_t *msg)
{
    assert(msg->id == FEEDBACK_ID && msg->dlc == 3 && !msg->ide && !msg->rtr);
    feedback = *msg;
    ++feedback_count;
    return CAN_SEND_OK;
}

const can_bus_t can0 = {.ioctl = install0, .send = send0, .status = bus_status};
const can_bus_t can3 = {.ioctl = install3, .send = send3, .status = bus_status};

/* Intentionally list CAN3 first; CAN0 is diagnostics only. */
canif_channel_t comm_ports[] = {
    {.bus = &can3, .channel = 3},
    {.bus = &can0, .channel = 0, .tx_failed = comm_diag_tx_failed},
};
const unsigned comm_port_count = sizeof(comm_ports) / sizeof(comm_ports[0]);

static canif_rx_fence_t can3_fence;
#define STD_DATA_MASK (CAN_MSK_IDE | CAN_MSK_RTR | CAN_MSK_SID)
const canif_route_t comm_routes[] = {
    {.channel = 0, .cid = DIAG_PHYS, .mask = STD_DATA_MASK, .receive = comm_diag_receive},
    {.channel = 0, .cid = DIAG_FUNC, .mask = STD_DATA_MASK, .receive = comm_diag_receive},
    {.channel = 3, .mask = CAN_MSK_RTR, .receive = comm_dbc_receive, .rx_fence = &can3_fence},
};
const unsigned comm_route_count = sizeof(comm_routes) / sizeof(comm_routes[0]);

uint32_t time_now_ms(void)
{
    return now_ms;
}

static void inject(unsigned channel, can_msg_t frame)
{
    if (channel == 0) {
        assert(receive_irq[0]);
        receive_irq[0](&can0, &frame);
        return;
    }
    assert(channel == 3 && receive_irq[1]);
    receive_irq[1](&can3, &frame);
}

static void step(uint32_t now)
{
    static uint32_t last_ms;
    const uint32_t elapsed = now - last_ms;
    last_ms = now;
    now_ms = now;
    comm_rx_run(now, elapsed);

    app_signal_tick(now);
    app_requested_on_t value;
    output_request = false;
    if (app_signal_read_requested_on(&value, NULL))
        output_request = value == APP_REQUESTED_ON_ON;
    output_pin = output_request && !output_blocked;
    app_confirmed_on_t confirmed = APP_CONFIRMED_ON_OFF;
    if (output_pin)
        confirmed = APP_CONFIRMED_ON_ON;
    assert(app_signal_write_confirmed_on(confirmed));
    assert(app_signal_write_measured_voltage((float)adc_mv / 1000.0f));

    comm_tx_run(elapsed);
}

static void expect_feedback(uint8_t pin_byte, uint8_t volt_low)
{
    assert(feedback_count > 0);
    assert(feedback.data[0] == pin_byte);
    assert(feedback.data[1] == volt_low);
    assert(feedback.data[2] == 0);
}

int main(void)
{
    const can_msg_t on = {.id = COMMAND_ID, .dlc = 2, .data = {0, 4}};
    const can_msg_t diag = {.id = DIAG_PHYS, .dlc = 8, .data = {2, 0x10, 1}};
    app_requested_on_t command;
    app_signal_status_t valid, invalid;

    app_signal_init();
    assert(comm_init() == 0);
    assert(canif_find(&can3) == &comm_ports[0]);
    assert(canif_find(&can0) == &comm_ports[1]);
    step(1);
    assert(!output_request && !output_pin);
    expect_feedback(0, 125);

    inject(0, on);
    inject(0, diag);
    step(2);
    assert(diag_count == 1);
    assert(!app_signal_read_requested_on(&command, NULL));
    assert(!output_request && !output_pin);

    now_ms = 3;
    inject(3, on);
    step(3);
    assert(output_request && output_pin);
    assert(app_signal_read_requested_on(&command, &valid) && command == APP_REQUESTED_ON_ON);
    assert(valid.updated_ms == 3);

    step(21);
    expect_feedback(0x40, 125);
    output_blocked = true;
    adc_mv = 2500;
    step(41);
    assert(output_request && !output_pin);
    expect_feedback(0, 250);

    output_blocked = false;
    step(82);
    assert(output_request && output_pin);
    can_msg_t wrong = on;
    wrong.dlc = 1;
    inject(3, wrong);
    wrong = on;
    wrong.ide = 1;
    inject(3, wrong);
    wrong = on;
    wrong.id = 0x100; /* Existing EVB's request ID. */
    inject(3, wrong);
    step(82);
    assert(app_signal_read_requested_on(&command, &invalid));
    assert(invalid.updated_ms == valid.updated_ms && invalid.generation == valid.generation);

    step(3 + TIMEOUT_MS);
    assert(!app_signal_read_requested_on(&command, &invalid));
    assert(!output_request && !output_pin);
    step(101);
    expect_feedback(0, 250);

    now_ms = 102;
    inject(3, on);
    step(102);
    assert(output_request && output_pin);
    step(121);
    expect_feedback(0x40, 250);
    return 0;
}
