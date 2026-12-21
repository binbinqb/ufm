/* Host-only EVB startup. Each scenario starts in a fresh process. */
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "canif_cfg.h"
#include "dbc_bindings.h"

#define main evb_main
#include "cvm0146_evb.c"
#undef main

static const char *scenario;
static uint32_t now;
static unsigned replies, first_frames, analog_sent, samples;
static bool pins[3];

enum { LED_R, LED_G, LED_B };

static void gpio_set_fast(unsigned pin, bool value)
{
    pins[pin] = value;
}

static bool gpio_get_fast(unsigned pin)
{
    /* 模拟绿色引脚未按请求拉起。 */
    if (pin == LED_G)
        return false;
    return pins[pin];
}

static float sample(const char *name)
{
    ++samples;
    if (strcmp(name, "I_AN_VBAT") == 0)
        return 12.0f;
    return 2.5f;
}

static const struct { float (*read)(const char *); } adc0 = {sample}, adc1 = {sample};
#define CONFIG_DRIVER_ADC0 1
#define CONFIG_DRIVER_ADC1 1
#define EVB_ADC_VREF 5.0f
#define rte_io_run run_board_io
#include "board_io.inc"
#undef rte_io_run
static unsigned installs, removals, submissions, polls, outputs;
static can_rx_handler_t irq0, irq1;

static bool load_timing_case(void)
{
    return strcmp(scenario, "load_timing") == 0;
}

static bool blink_case(void)
{
    return strcmp(scenario, "blink") == 0;
}

static bool running_normally(void)
{
    return strcmp(scenario, "normal") == 0 || load_timing_case() || blink_case();
}

static int register_irq(can_rx_handler_t *irq, va_list args)
{
    can_rx_handler_t callback = va_arg(args, can_rx_handler_t);
    if (callback)
    {
        ++installs;
        if (irq == &irq1 && strcmp(scenario, "irq_failure") == 0)
        {
            return -1;
        }
    }
    else
    {
        ++removals;
    }
    *irq = callback;
    return 0;
}

static int install0(int cmd, ...)
{
    assert(cmd == CAN_IOCTL_ISR_RX0);
    va_list args;
    va_start(args, cmd);
    int result = register_irq(&irq0, args);
    va_end(args);
    return result;
}

static int install1(int cmd, ...)
{
    assert(cmd == CAN_IOCTL_ISR_RX0);
    va_list args;
    va_start(args, cmd);
    int result = register_irq(&irq1, args);
    va_end(args);
    return result;
}

static int send_frame(const can_msg_t *msg)
{
    assert(running_normally() && msg->dlc <= 8);
    if (msg->id == DIAG_RESP)
    {
        if (msg->data[0] == 0x10) {
            assert(msg->data[2] == 0x62);
            ++first_frames;
            if (now == 5)
                return CAN_SEND_ERROR;
        } else {
            /* 失败或离线后不允许旧传输继续发连续帧。 */
            assert(msg->data[0] == 2 && msg->data[1] == 0x7e);
            ++replies;
        }
    }
    if (msg->id == 0x210 && strcmp(scenario, "normal") == 0)
    {
        if (analog_sent == 0)
            assert(now == 1 && samples == 0 && !(msg->data[6] & 1u));
        else
            assert(samples > 0 && (msg->data[6] & 1u));
        ++analog_sent;
    }
    ++submissions;
    return 0;
}

static int status(can_status_t *s)
{
    ++polls;
    s->state = CAN_NODE_ERROR_ACTIVE;
    if (strcmp(scenario, "normal") == 0 && now == 7)
        s->state = CAN_NODE_BUS_OFF;
    return 0;
}

const can_bus_t can0 = {.ioctl=install0, .send=send_frame, .status=status};
const can_bus_t can1 = {.ioctl=install1, .send=send_frame, .status=status};

void sys_init(void) {}
int evb_adc_init(void) { return 0; }
int evb_i2c_init(void) { return 0; }
void evb_peripherals_init(void) {}
uint32_t time_get(int offset) { return now + offset; }
unsigned evb_buttons(void)
{
    if (blink_case() || (load_timing_case() && (now < 210u || now >= 603u)))
    {
        return 0;
    }
    return EVB_S2;
}

int evb_can_init(void)
{
    if (strcmp(scenario, "dbc_failure") == 0)
    {
        dbc_can1.node = DBCCOMM_NODE_NUM;
    }
    if (strcmp(scenario, "driver_failure") == 0)
    {
        return -1;
    }
    return 0;
}

static void inject_authority(uint8_t value)
{
    can_msg_t frame = {.id = 0x251, .dlc = 1, .data = {value}};
    assert(irq1);
    irq1(&can1, &frame);
}

static void inject_loads(uint8_t requests, uint8_t period, uint8_t on)
{
    can_msg_t frame = {.id = 0x100, .dlc = 8, .data = {requests, 0, period, 0, on, 0}};
    assert(irq0);
    irq0(&can0, &frame);
}

void sys_update(void)
{
    ++now;
    if (strcmp(scenario, "normal") == 0 && now >= 2 && now <= 9)
    {
        can_msg_t request = {.id=DIAG_PHYS, .dlc=8, .data={2, 0x3e, 0}};
        if (now == 2)
        {
            irq0(&can0, &request);
            irq0(&can0, &request);
        }
        if (now == 3)
        {
            assert(replies == 2);
            request.ide = 1;
            irq0(&can0, &request);
            request.ide = 0;
            request.rtr = 1;
            irq0(&can0, &request);
        }
        if (now == 4)
        {
            request.id = DIAG_FUNC;
            request.data[0] = 0x10;
            request.data[1] = 12;
            irq0(&can0, &request);
        }
        if (now == 5 || now == 6) {
            /* 第一次版本号应答被驱动拒绝，下一次必须能重新发送首帧。 */
            can_msg_t read_version = {.id=DIAG_PHYS, .dlc=8, .data={3, 0x22, 0xf1, 0x89}};
            irq0(&can0, &read_version);
        }
        if (now == 8) {
            /* 第 7 ms 离线。恢复后旧传输的流控帧应无效。 */
            can_msg_t flow = {.id=DIAG_PHYS, .dlc=8, .data={0x30}};
            irq0(&can0, &flow);
        }
        if (now == 9)
            irq0(&can0, &request);
    }
    if (load_timing_case())
    {
        if (now == 1u || now == 624u)
        {
            inject_authority(0x10);
        }
        if (now == 2u || now == 240u || now == 400u || now == 580u || now == 781u)
        {
            /* Master on; all three loads request ON. */
            inject_loads(0x55, 100, 50);
        }
        if (now == 782u)
        {
            inject_authority(0x00);
        }
        return;
    }
    if (blink_case())
    {
        switch (now)
        {
        case 1: inject_authority(0x10); inject_loads(0x6a, 100, 50); break;
        case 110: inject_loads(0x55, 0, 50); break;
        case 111: inject_loads(0x55, 1, 50); break;
        case 112: inject_loads(0x55, 100, 0); break;
        case 113: inject_loads(0x66, 100, 100); break;
        case 114: inject_loads(0x7d, 100, 50); break;
        case 115: inject_loads(0x15, 100, 50); break;
        }
        return;
    }
    if (now == 1 && running_normally())
    {
        /* Authorize CAN0 load 1. Period 1000 ms, on time 500 ms. */
        can_msg_t auth = {.id = 0x251, .dlc = 1, .data = {0x10}};
        can_msg_t cmd = {.id = 0x100, .dlc = 8, .data = {0x44, 0, 0xe8, 3, 0xf4, 1}};
        assert(irq0 && irq1);
        irq1(&can1, &auth);
        irq0(&can0, &cmd);
    }
}

static void expect_loads(evb_load_outputs_t loads, unsigned mask)
{
    assert(loads.load0 == ((mask & 1u) != 0u));
    assert(loads.load1 == ((mask & 2u) != 0u));
    assert(loads.load2 == ((mask & 4u) != 0u));
}

static void check_load_timing(bool stable, evb_load_outputs_t loads)
{
    assert(stable == (now >= 230u && now < 623u));
    switch (now)
    {
    case 1: case 202: case 229: case 623: case 780: case 782:
        expect_loads(loads, 0);
        break;
    case 2: case 201: case 600: case 624: case 779: case 781:
        expect_loads(loads, 7);
        break;
    case 230: case 601: case 622:
        expect_loads(loads, 1);
        break;
    }
}

static void check_blink(bool stable, evb_load_outputs_t loads)
{
    app_signal_status_t status;
    app_load0_request_t request;
    assert(!stable);
    switch (now)
    {
    case 1: case 49: case 100: case 109: case 110: case 111: case 112:
        expect_loads(loads, 7);
        assert(app_signal_read_load0_request(&request, &status));
        assert(request == APP_LOAD0_REQUEST_BLINK && status.updated_ms == 1u);
        break;
    case 50: case 99: case 115: case 116:
        expect_loads(loads, 0);
        break;
    case 113: /* ON is independent of malformed blink timing. */
        expect_loads(loads, 2);
        break;
    case 114: /* ON, INVALID, INVALID. */
        expect_loads(loads, 1);
        break;
    }
}

void rte_io_run(uint32_t t, bool stable, evb_load_outputs_t loads)
{
    ++outputs;
    assert(t == now);
    run_board_io(t, stable, loads);
    assert(pins[LED_R] == loads.load0 && pins[LED_G] == loads.load1 && pins[LED_B] == loads.load2);
    app_load1_state_t feedback;
    uint32_t duty;
    assert(app_signal_read_load1_state(&feedback, NULL) && feedback == APP_LOAD1_STATE_OFF);
    assert(app_signal_read_load1_duty_pct(&duty, NULL) && duty == 0);
    if (load_timing_case())
    {
        check_load_timing(stable, loads);
        return;
    }
    if (blink_case())
    {
        check_blink(stable, loads);
        return;
    }
    assert(stable == (now >= 21));
    assert(loads.load0 == stable);
    assert(loads.load1 == (running_normally() && now < 201));
}

void sys_feed(void)
{
    uint32_t end = 201u;
    if (load_timing_case())
    {
        end = 782u;
    }
    if (blink_case())
    {
        end = 116u;
    }
    if (now < end)
    {
        return;
    }
    assert(outputs == end);
    if (running_normally())
    {
        if (strcmp(scenario, "normal") == 0)
        {
            assert(replies == 3 && first_frames == 2 && analog_sent > 1);
            /* 禁用 DBC TX 不撤回 CanIf 已接管的帧。 */
            unsigned previous = analog_sent;
            assert(can1_evb_analog_inputs_send());
            dbc_bind_enable_tx(DBCCOMM_NODE_1, false);
            assert(!can1_evb_analog_inputs_send());
            canif_tx_run();
            assert(analog_sent == previous + 1);
        }
        assert(installs == 2 && !removals && submissions > 0 && polls > 0);
    }
    else
    {
        assert(!irq0 && !irq1 && !polls && !submissions);
        assert(!dbc_can0.rx.enabled && !dbc_can1.tx.enabled);
        if (strcmp(scenario, "irq_failure") == 0)
        {
            assert(installs == 2 && removals == 1);
            assert(!canif_find(&can0));
        }
        else
        {
            assert(!installs);
        }
    }
    exit(0);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    scenario = argv[1];
    return evb_main();
}
