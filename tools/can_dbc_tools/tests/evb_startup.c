/* Host-only EVB startup. Each scenario starts in a fresh process. */
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "canif_cfg.h"
#include "dbc_bindings.h"
#if CONFIG_LIB_SHELL == 1 && CONFIG_CANIF_CMD == 1
#include "shell/cmd.h"
extern cmd_t entry_canif;
#endif

#define main evb_main
#include "cvm0146_evb.c"
#undef main

static const char *scenario;
static uint32_t now;
static unsigned replies, first_frames, analog_sent, samples;
static unsigned foreground_steps, state_frames;
static bool pins[3];
static unsigned s2_reads, s3_reads, s4_reads;

typedef unsigned led_t, led_status_t, gpio_t;
enum { LED_R, LED_G, LED_B, S2, S3, S4 };
static bool s2_pressed(void);
static bool s3_pressed, fail_pwm;
static float pot_voltage = 2.5f;
static unsigned writes, last_duty;

static int set_pwm(unsigned duty)
{
    ++writes;
    last_duty = duty;
    if (fail_pwm && duty != 0)
        return -1;
    return 0;
}

static const struct { int (*set)(unsigned); } pwm20 = {set_pwm};

static int failed_read = -1, failed_write = -1;
static int gpio_set_fast(unsigned pin, bool value)
{
    if ((int)pin == failed_write)
        return -1;
    pins[pin] = value;
    return 0;
}

static int gpio_read_fast(unsigned pin)
{
    if ((int)pin == failed_read)
        return -1;
    if (pin == S2) {
        ++s2_reads;
        return s2_pressed();
    }
    if (pin == S3) {
        ++s3_reads;
        return s3_pressed;
    }
    if (pin == S4) {
        ++s4_reads;
        return false;
    }
    /* 模拟绿色引脚未按请求拉起。 */
    if (pin == LED_G)
        return false;
    return pins[pin];
}

typedef int adc_t;
static const adc_t adc0 = 0, adc1 = 1;

static float adc_read(const adc_t *dev, const char *name)
{
    assert(dev == &adc0 || dev == &adc1);
    ++samples;
    if (strcmp(name, "I_AN_VBAT") == 0)
        return 12.0f;
    return pot_voltage;
}


#define CONFIG_DRIVER_ADC0 1
#define CONFIG_DRIVER_ADC1 1
#define CONFIG_DRIVER_PWM2 1
#define rte_io_run run_board_io
#include "evb_io.c"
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

static bool foreground_case(void)
{
    return strcmp(scenario, "foreground") == 0;
}

static bool rx_handoff_case(void)
{
    return strcmp(scenario, "rx_handoff") == 0;
}

static bool running_normally(void)
{
    if (rx_handoff_case() || strcmp(scenario, "tick_wrap") == 0)
        return true;
    return strcmp(scenario, "normal") == 0 || load_timing_case() || blink_case() || foreground_case();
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
    if (foreground_case() && msg->id == 0x180)
    {
        ++state_frames;
        if (now == 1)
        {
            assert((msg->data[0] & 3u) == 0u && msg->data[2] == 0u);
        }
        else
        {
            assert(now == 25 && outputs == 2);
            assert((msg->data[0] & 3u) == 1u && msg->data[2] == 100u);
        }
    }
    ++submissions;
    return 0;
}

static int status(can_status_t *s)
{
    ++polls;
    s->bus_off_generation = 0;
    s->state = CAN_NODE_ERROR_ACTIVE;
    if (strcmp(scenario, "normal") == 0 && now == 7)
        s->state = CAN_NODE_BUS_OFF;
    return 0;
}

const can_bus_t can0 = {.ioctl=install0, .send=send_frame, .status=status};
const can_bus_t can1 = {.ioctl=install1, .send=send_frame, .status=status};

uint32_t evb_reset_reason(void)
{
    uint32_t value = 0;
    assert(!app_signal_read_reset_reason(&value, NULL));
    assert(value == 15u);
    return 2u;
}

void sys_init(void)
{
    if (strcmp(scenario, "tick_wrap") == 0)
        now = UINT32_MAX;
}
int evb_adc_init(void)
{
    if (strcmp(scenario, "driver_failure") == 0)
        return -7;
    return 0;
}
int evb_i2c_init(void)
{
    if (strcmp(scenario, "driver_failure") == 0)
        return -8;
    return 0;
}
void evb_peripherals_init(void) {}
uint32_t time_now_ms(void) { return now; }
static bool s2_pressed(void)
{
    if (rx_handoff_case() || strcmp(scenario, "tick_wrap") == 0)
        return false;
    if (foreground_case() || blink_case() || (load_timing_case() && (now < 210u || now >= 603u)))
    {
        return 0;
    }
    return true;
}

int evb_can_init(unsigned required_ports)
{
    assert(required_ports == 3U);
    uint32_t reason;
    assert(app_signal_read_reset_reason(&reason, NULL) && reason == 2u);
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

static void queue_rx_handoff_frames(void)
{
    switch (now)
    {
    case 0:
        now = 100;
        inject_authority(0x10);
        inject_loads(0x40, 100, 50);
        break;
    case 100:
        /* Queue a new command 1 ms before expiry, without running the foreground. */
        now = 299;
        inject_loads(0x41, 100, 50);
        now = 300;
        break;
    case 300: {
        can_msg_t overlong = {.id=0x251, .dlc=2, .data={0x00}};
        now = 498;
        irq1(&can1, &overlong);
        break;
    }
    case 498:
        now = 499;
        break;
    default:
        abort();
    }
}

void sys_update(void)
{
    if (strcmp(scenario, "tick_wrap") == 0) {
        ++foreground_steps;
        if (foreground_steps == 1) {
            ++now; /* MAX -> 0: the IRQ and foreground both see a valid zero. */
            inject_authority(0x10);
            inject_loads(0x41, 100, 50);
        } else if (foreground_steps == 2) {
            ++now;
        } else if (foreground_steps == 3) {
            now = 199;
        } else {
            now = 200;
        }
        return;
    }
    if (rx_handoff_case())
    {
        queue_rx_handoff_frames();
        return;
    }
    if (foreground_case())
    {
        ++foreground_steps;
        switch (foreground_steps)
        {
        case 1:
            now = 1;
            inject_authority(0x10);
            inject_loads(0x40, 100, 50);
            break;
        case 2: {
            /* Same tick: CAN and diagnostics still run, but GPIO stays unchanged. */
            can_msg_t request = {.id=DIAG_PHYS, .dlc=8, .data={2, 0x3e, 0}};
            inject_loads(0x41, 100, 50);
            irq0(&can0, &request);
            break;
        }
        case 3:
            now = 25;
            break;
        default:
            abort();
        }
        return;
    }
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

static void check_rx_handoff(bool stable, evb_load_outputs_t loads)
{
    app_load0_request_t request;
    app_signal_status_t status;
    assert(!stable);
    const bool valid = app_signal_read_load0_request(&request, &status);
    if (now == 100)
    {
        expect_loads(loads, 0);
        assert(valid && request == APP_LOAD0_REQUEST_OFF);
        assert(status.updated_ms == 100 && status.generation == 1);
        return;
    }

    assert(request == APP_LOAD0_REQUEST_ON);
    assert(status.updated_ms == 299 && status.generation == 2);
    if (now == 499)
    {
        assert(!valid);
        expect_loads(loads, 0);
        return;
    }
    assert(now == 300 || now == 498);
    assert(valid);
    expect_loads(loads, 1);

    app_tester_authority_t authority;
    assert(app_signal_read_tester_authority(&authority, &status));
    assert(status.updated_ms == 100 && status.generation == 1);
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
    if (strcmp(scenario, "tick_wrap") == 0) {
        app_load0_request_t request;
        app_signal_status_t status;
        bool valid = app_signal_read_load0_request(&request, &status);
        assert(valid == (now < 200));
        assert(status.updated_ms == 0 && status.generation == 1);
        assert(loads.load0 == valid);
        return;
    }
    if (rx_handoff_case())
    {
        check_rx_handoff(stable, loads);
        return;
    }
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
    if (foreground_case())
    {
        assert(!stable);
        assert(loads.load0 == (now == 25));
        return;
    }
    assert(stable == (now >= 21));
    assert(loads.load0 == stable);
    assert(loads.load1 == (running_normally() && now < 201));
}

void sys_feed(void)
{
    if (strcmp(scenario, "tick_wrap") == 0) {
        assert(outputs == foreground_steps);
        if (foreground_steps <= 2)
            assert(evb_health.max_interval_ms == 1);
        if (now == 200)
            exit(0);
        return;
    }
    if (rx_handoff_case())
    {
        if (now == 499)
        {
            assert(evb_health.control_runs == 4 && evb_health.max_interval_ms == 200);
            assert(outputs == 4 && !pins[LED_R]);
            exit(0);
        }
        return;
    }
    if (foreground_case())
    {
        if (foreground_steps == 1)
        {
            assert(outputs == 1 && state_frames == 1 && !pins[LED_R]);
            assert(!samples && !replies);
            assert(s2_reads == 1 && !s3_reads && !s4_reads);
            return;
        }
        if (foreground_steps == 2)
        {
            app_load0_request_t request;
            assert(app_signal_read_load0_request(&request, NULL) && request == APP_LOAD0_REQUEST_ON);
            assert(outputs == 1 && state_frames == 1 && !pins[LED_R]);
            assert(!samples && replies == 1);
            assert(s2_reads == 1 && !s3_reads && !s4_reads);
            return;
        }
        assert(outputs == 2 && state_frames == 2 && pins[LED_R]);
        assert(samples == 3 && replies == 1);
        assert(s2_reads == 2 && s3_reads == 1 && !s4_reads);
        exit(0);
    }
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
    assert(evb_health.control_runs == end && evb_health.max_interval_ms == 1);
    if (strcmp(scenario, "driver_failure") == 0)
    {
        assert(evb_health.adc_init == -7 && evb_health.i2c_init == -8);
        assert(evb_health.can_init != 0 && !evb_health.comm_attempted);
        assert(evb_health.adc_start.active && evb_health.adc_start.occurrences == 1);
        assert(evb_health.i2c_start.active && evb_health.i2c_start.occurrences == 1);
        assert(evb_health.can_start.active && evb_health.can_start.occurrences == 1);
        assert(!evb_health.comm_start.active && evb_health.comm_start.occurrences == 0);
        assert(evb_health.adc_start.first_ms == 0 && evb_health.adc_start.last_ms == 0);
        assert(evb_health.can_start.first_ms == 0 && evb_health.can_start.last_ms == 0);
        assert(evb_health.i2c_start.first_ms == 0 && evb_health.i2c_start.last_ms == 0);
    }
    else
    {
        assert(evb_health.comm_attempted && !evb_health.can_init);
        assert((evb_health.comm_init == 0) == running_normally());
        assert(!evb_health.adc_start.active && !evb_health.can_start.active);
        assert(!evb_health.i2c_start.active);
        assert(evb_health.comm_start.active == !running_normally());
        assert(evb_health.comm_start.occurrences == (unsigned)!running_normally());
        assert(evb_health.comm_start.first_ms == 0 && evb_health.comm_start.last_ms == 0);
    }
    assert((evb_health.comm_runs > 0) == running_normally());
    if (running_normally())
    {
        if (strcmp(scenario, "normal") == 0)
        {
            assert(replies == 3 && first_frames == 2 && analog_sent > 1);
            for (unsigned i = 0; i < comm_port_count; ++i)
            {
                assert(!comm_faults[i].status_error.active);
                assert(comm_faults[i].status_error.occurrences == 0);
                assert(!comm_faults[i].bus_off.active);
                assert(comm_faults[i].bus_off.occurrences == 1);
                assert(comm_faults[i].bus_off.first_ms == 7);
                assert(comm_faults[i].bus_off.recovered_ms == 8);
            }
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

#if CONFIG_LIB_SHELL == 1 && CONFIG_CANIF_CMD == 1
static int check_shell_commands(void)
{
    char *tx_off[] = {"CANIF", "tx", "0"};
    char *tx_on[] = {"CANIF", "tx", "1"};
    char *invalid_tx[] = {"CANIF", "tx", "01"};
    char *invalid_rx[] = {"CANIF", "rx", "0", "10"};
    char *rx_off[] = {"CANIF", "rx", "0", "0"};
    char *rx_on[] = {"CANIF", "rx", "0", "1"};
    app_load0_request_t request;

    app_signal_init();
    assert(comm_init() == 0);
    assert(strcmp(entry_canif.name, "CANIF") == 0);
    assert(entry_canif.func(3, tx_off) == 0);
    assert(!dbc_can0.tx.enabled && !dbc_can1.tx.enabled);
    assert(entry_canif.func(3, invalid_tx) == 0);
    assert(!dbc_can0.tx.enabled && !dbc_can1.tx.enabled);
    assert(entry_canif.func(3, tx_on) == 0);
    assert(dbc_can0.tx.enabled && dbc_can1.tx.enabled);

    assert(entry_canif.func(4, rx_off) == 0);
    assert(!dbc_can0.rx.enabled && dbc_can1.rx.enabled);
    assert(entry_canif.func(4, invalid_rx) == 0);
    assert(!dbc_can0.rx.enabled && dbc_can1.rx.enabled);
    inject_loads(0x41, 100, 50);
    assert(entry_canif.func(4, rx_on) == 0);
    comm_rx_run(now, 0);
    assert(!app_signal_read_load0_request(&request, NULL));
    inject_loads(0x41, 100, 50);
    comm_rx_run(now, 0);
    assert(app_signal_read_load0_request(&request, NULL) && request == APP_LOAD0_REQUEST_ON);
    return 0;
}
#endif

/* Keep a real, authorized CAN manual demand present while S3 becomes unreadable. */
static void check_red_at(uint32_t at_ms, unsigned duty, app_led_rgb_mode_t mode)
{
    evb_load_outputs_t loads = {0};
    app_led_rgb_mode_t actual;
    now = at_ms;
    run_board_io(now, false, loads);
    assert(last_duty == duty);
    assert(app_signal_read_led_rgb_mode(&actual, NULL) && actual == mode);
}

static void check_s3_failure(void)
{
    can_msg_t rgb = {.id = 0x110, .dlc = 4, .data = {1, 150, 0, 0}};
    app_button_s3_pressed_t button;
    app_signal_init();
    assert(comm_init() == 0);
    now = 1;
    inject_authority(0x10);
    irq0(&can0, &rgb);
    comm_rx_run(now, 0);
    assert(red_duty_pct(false, true, 500) == 75);

    s3_pressed = true;
    check_red_at(10, 75, APP_LED_RGB_MODE_MANUAL);
    check_red_at(30, 50, APP_LED_RGB_MODE_MANUAL);
    failed_read = S3;
    check_red_at(40, 0, APP_LED_RGB_MODE_INVALID);
    check_red_at(70, 0, APP_LED_RGB_MODE_INVALID);
    assert(app_signal_read_button_s3_pressed(&button, NULL) && button == APP_BUTTON_S3_PRESSED_PRESSED);

    failed_read = -1;
    check_red_at(80, 0, APP_LED_RGB_MODE_INVALID);
    check_red_at(90, 0, APP_LED_RGB_MODE_INVALID);
    check_red_at(100, 50, APP_LED_RGB_MODE_MANUAL);
    s3_pressed = false;
    check_red_at(110, 50, APP_LED_RGB_MODE_MANUAL);
    check_red_at(130, 75, APP_LED_RGB_MODE_MANUAL);

    /* Even a previously remote owner must requalify. Bounce and a second
     * read failure both discard the partial recovery interval. */
    failed_read = S3;
    check_red_at(140, 0, APP_LED_RGB_MODE_INVALID);
    failed_read = -1;
    check_red_at(150, 0, APP_LED_RGB_MODE_INVALID);
    s3_pressed = true;
    check_red_at(160, 0, APP_LED_RGB_MODE_INVALID);
    s3_pressed = false;
    check_red_at(170, 0, APP_LED_RGB_MODE_INVALID);
    failed_read = S3;
    check_red_at(180, 0, APP_LED_RGB_MODE_INVALID);
    failed_read = -1;
    check_red_at(190, 0, APP_LED_RGB_MODE_INVALID);
    check_red_at(200, 0, APP_LED_RGB_MODE_INVALID);
    now = 201;
    inject_authority(0x10);
    irq0(&can0, &rgb);
    comm_rx_run(now, 200);
    check_red_at(210, 75, APP_LED_RGB_MODE_MANUAL);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    scenario = argv[1];
#if CONFIG_LIB_SHELL == 1 && CONFIG_CANIF_CMD == 1
    if (strcmp(scenario, "shell_commands") == 0)
        return check_shell_commands();
#endif
    if (strcmp(scenario, "s3_selector") == 0) {
        check_s3_failure();
        return 0;
    }
    if (strcmp(scenario, "gpio_faults") == 0) {
        evb_load_outputs_t loads = {.load0 = true};
        app_load0_state_t state;
        app_signal_init();
        failed_read = S2;
        assert(!evb_s2_pressed());
        failed_read = LED_R;
        run_board_io(0, false, loads);
        assert(app_signal_read_load0_state(&state, NULL) && state == APP_LOAD0_STATE_INVALID);
        failed_read = -1;
        failed_write = LED_R;
        loads.load0 = false;
        run_board_io(1, false, loads);
        assert(app_signal_read_load0_state(&state, NULL) && state == APP_LOAD0_STATE_FAULT);
        assert(pins[LED_R]);
        uint32_t duty;
        assert(app_signal_read_load0_duty_pct(&duty, NULL) && duty == 100u);
        failed_read = LED_R;
        run_board_io(2, false, loads);
        assert(app_signal_read_load0_state(&state, NULL) && state == APP_LOAD0_STATE_INVALID);
        assert(app_signal_read_load0_duty_pct(&duty, NULL) && duty == 100u);
        failed_read = -1;
        failed_write = -1;
        run_board_io(2, false, loads);
        assert(app_signal_read_load0_state(&state, NULL) && state == APP_LOAD0_STATE_OFF);
        assert(!pins[LED_R]);
        return 0;
    }
    if (strcmp(scenario, "pwm_retry") == 0)
    {
        evb_load_outputs_t loads = {0};
        app_led_rgb_mode_t mode;
        app_analog_valid_t analog;
        app_signal_init();
        s3_pressed = true;
        run_board_io(9, false, loads);
        assert(!samples && !writes);
        run_board_io(10, false, loads);
        assert(samples == 3 && writes == 1 && last_duty == 0);
        fail_pwm = true;
        run_board_io(30, false, loads);
        assert(writes == 3 && last_duty == 0);
        assert(app_signal_read_led_rgb_mode(&mode, NULL) && mode == APP_LED_RGB_MODE_INVALID);
        assert(pwm_write_fault.active && pwm_write_fault.occurrences == 1);
        assert(pwm_write_fault.first_ms == 30 && pwm_write_fault.last_ms == 30);
        fail_pwm = false;
        run_board_io(40, false, loads);
        assert(writes == 4 && last_duty == 50);
        assert(!pwm_write_fault.active && pwm_write_fault.recovered_ms == 40);
        run_board_io(50, false, loads);
        assert(writes == 4);
        assert(!adc_sample_fault.active && adc_sample_fault.occurrences == 0);
        pot_voltage = 5.1f;
        run_board_io(60, false, loads);
        assert(writes == 5 && last_duty == 0);
        assert(app_signal_read_analog_valid(&analog, NULL) && analog == APP_ANALOG_VALID_INVALID);
        assert(adc_sample_fault.active && adc_sample_fault.occurrences == 1);
        assert(adc_sample_fault.first_ms == 60 && adc_sample_fault.last_ms == 60);
        return 0;
    }
    return evb_main();
}
