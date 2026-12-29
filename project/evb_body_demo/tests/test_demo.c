/**
 * @file    test_demo.c
 * @brief   Exercise real EVB Body Demo firmware entry points with Host I/O substitutes.
 * @details Software acceptance and output requests are not evidence of physical CAN delivery.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_signals.h"
#include "body_demo.h"
#include "canif.h"
#include "dbc_bindings.h"
#include "dbc_generated_can0.h"
#include "dbc_generated_can1.h"
#include "ulp/adc.h"
#include "ulp/gpio.h"
#include "ulp/pwm.h"

#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))
#define KEY_S2 0 /** @brief Physical key S2 in the fixture. */
#define KEY_S4 2 /** @brief Physical key S4 in the fixture. */

static bool fail_event_action;

bool __real_app_signal_request_button_event(const app_button_event_t *value);
bool __wrap_app_signal_request_button_event(const app_button_event_t *value)
{
    if (fail_event_action) {
        app_button_event_t invalid = *value;
        fail_event_action = false;
        invalid.button_event_action = (app_button_event_action_t)2;
        return __real_app_signal_request_button_event(&invalid);
    }
    return __real_app_signal_request_button_event(value);
}

static uint32_t now_ms;
static int key_level[3];
static int led_level[3], led_read_override[3] = {-2, -2, -2};
static unsigned led_calls[3], pwm_calls[3], pwm_init_calls, alias_init_calls;
static unsigned cfg_calls, cfg_fail_call;
static int led_reject_once[3];
static int pwm_level[3], pwm_reject_next[3];
static int pwm_init_result;
static unsigned adc_init_calls[2], scans_calls[2], reads_calls[2];
static uint32_t scans[2];
static int adc_init_result[2], adc_ioctl_result[2];
static float pot1, pot2, vbat;
static unsigned can_init_arg, can_init_calls;
static int can_init_result;
static unsigned can_cb_install[2], can_cb_remove[2];
static can_rx_handler_t can_receive[2];
static can_status_t statuses[2];
static unsigned status_count[2], status_fail_call[2], status_epoch_call[2];
static bool status_always_fail[2];
static int send_result[2];
static struct {
    unsigned port;
    uint32_t tick;
    can_msg_t frame;
} trace[4096];
static size_t trace_n;

const gpio_t gpio_LED_R = {.name = "LED_R"};
const gpio_t gpio_LED_G = {.name = "LED_G"};
const gpio_t gpio_LED_B = {.name = "LED_B"};
const gpio_t gpio_S2 = {.name = "S2"};
const gpio_t gpio_S3 = {.name = "S3"};
const gpio_t gpio_S4 = {.name = "S4"};
static gpio_t *const led[3] = {&gpio_LED_R, &gpio_LED_G, &gpio_LED_B};
static gpio_t *const key[3] = {&gpio_S2, &gpio_S3, &gpio_S4};

uint32_t time_now_ms(void) { return now_ms; }
void sys_init(void) {}
void sys_update(void) {}
void sys_feed(void) {}

int gpio_cfg_h(int handle)
{
    (void)handle;
    ++cfg_calls;
    if (cfg_calls == cfg_fail_call)
        return -1;
    return 0;
}

int gpio_set_h(int handle, int high)
{
    for (unsigned i = 0; i < COUNT_OF(led); ++i) {
        if (handle != (int)(uintptr_t)led[i])
            continue;
        assert(high == 0 || high == 1);
        ++led_calls[i];
        if (led_reject_once[i] > 0) {
            --led_reject_once[i];
            return -1;
        }
        led_level[i] = high;
        return 0;
    }
    assert(!"unexpected GPIO output owner");
    return -1;
}

int gpio_read_checked(gpio_t *pin)
{
    for (unsigned i = 0; i < COUNT_OF(key); ++i) {
        if (pin == key[i])
            return key_level[i];
        if (pin == led[i]) {
            if (led_read_override[i] != -2)
                return led_read_override[i];
            return led_level[i];
        }
    }
    assert(!"unknown GPIO read");
    return -1;
}

static int pwm_init(const pwm_cfg_t *cfg)
{
    assert(cfg && cfg->hz == 1000 && cfg->fs == 100);
    ++pwm_init_calls;
    return pwm_init_result;
}

static int pwm_alias_init(const pwm_cfg_t *cfg)
{
    (void)cfg;
    ++alias_init_calls;
    assert(!"channel PWM initialization reinitializes MFT2");
    return -1;
}

static int pwm_set(unsigned i, int value)
{
    assert(pwm_init_result == 0);
    assert(pwm_init_calls == 1U);
    assert(value >= 0 && value <= 100);
    ++pwm_calls[i];
    if (pwm_reject_next[i] > 0) {
        --pwm_reject_next[i];
        return -1;
    }
    pwm_level[i] = value;
    return 0;
}
static int pwm_set_0(int value) { return pwm_set(0, value); }
static int pwm_set_6(int value) { return pwm_set(1, value); }
static int pwm_set_7(int value) { return pwm_set(2, value); }

const pwm_bus_t pwm2 = {.init = pwm_init, .set = pwm_set_0};
const pwm_bus_t pwm20 = {.init = pwm_alias_init, .set = pwm_set_0};
const pwm_bus_t pwm26 = {.init = pwm_alias_init, .set = pwm_set_6};
const pwm_bus_t pwm27 = {.init = pwm_alias_init, .set = pwm_set_7};

int board_adc0_init(void) { ++adc_init_calls[0]; return adc_init_result[0]; }
int board_adc1_init(void) { ++adc_init_calls[1]; return adc_init_result[1]; }

struct adc_device { unsigned index; };
adc_t adc0 = {0};
adc_t adc1 = {1};

int adc_get_scans(const adc_t *adc, uint32_t *ndx)
{
    unsigned i = adc->index;
    assert(adc_init_calls[i] == 1U && adc_init_result[i] == 0);
    assert(ndx);
    ++scans_calls[i];
    if (adc_ioctl_result[i] != 0) {
        return adc_ioctl_result[i];
    }
    *ndx = scans[i];
    return 0;
}

static float adc_read0(const char *name)
{
    assert(adc_init_calls[0] == 1U && adc_init_result[0] == 0);
    ++reads_calls[0];
    if (strcmp(name, "AN_POT_1") == 0)
        return pot1;
    assert(strcmp(name, "I_AN_VBAT") == 0);
    return vbat;
}
static float adc_read1(const char *name)
{
    assert(adc_init_calls[1] == 1U && adc_init_result[1] == 0);
    ++reads_calls[1];
    assert(strcmp(name, "AN_POT_2") == 0);
    return pot2;
}

float adc_read(const adc_t *adc, const char *name)
{
    if (adc == &adc0) {
        return adc_read0(name);
    }
    return adc_read1(name);
}

int evb_can_init(unsigned required_ports)
{
    ++can_init_calls;
    can_init_arg = required_ports;
    return can_init_result;
}

static int can_install(unsigned port, int cmd, va_list args)
{
    assert(cmd == CAN_IOCTL_ISR_RX0);
    can_receive[port] = va_arg(args, can_rx_handler_t);
    if (can_receive[port])
        ++can_cb_install[port];
    else
        ++can_cb_remove[port];
    return 0;
}
static int can_ioctl0(int cmd, ...)
{
    va_list args;
    va_start(args, cmd);
    const int rc = can_install(0, cmd, args);
    va_end(args);
    return rc;
}
static int can_ioctl1(int cmd, ...)
{
    va_list args;
    va_start(args, cmd);
    const int rc = can_install(1, cmd, args);
    va_end(args);
    return rc;
}

static int observe_status(unsigned port, can_status_t *dst)
{
    assert(dst);
    ++status_count[port];
    if (status_always_fail[port] || status_fail_call[port] == status_count[port])
        return -1;
    if (status_epoch_call[port] == status_count[port])
        ++statuses[port].bus_off_generation;
    *dst = statuses[port];
    return 0;
}
static int can_status0(can_status_t *dst) { return observe_status(0, dst); }
static int can_status1(can_status_t *dst) { return observe_status(1, dst); }

static int can_send(unsigned port, const can_msg_t *frame)
{
    assert(frame && frame->dlc <= 8 && trace_n < COUNT_OF(trace));
    if (send_result[port] != CAN_SEND_OK)
        return send_result[port];
    trace[trace_n].port = port;
    trace[trace_n].tick = now_ms;
    trace[trace_n].frame = *frame;
    ++trace_n;
    return CAN_SEND_OK;
}
static int can_send0(const can_msg_t *frame) { return can_send(0, frame); }
static int can_send1(const can_msg_t *frame) { return can_send(1, frame); }

const can_bus_t can0 = {.ioctl = can_ioctl0, .status = can_status0, .send = can_send0};
const can_bus_t can1 = {.ioctl = can_ioctl1, .status = can_status1, .send = can_send1};

static void init_at(uint32_t t)
{
    now_ms = t;
    pot1 = 2.5f;
    pot2 = 1.0f;
    vbat = 12.0f;
    body_demo_init();
    assert(can_init_calls == 1 && can_init_arg == 3U);
    assert(alias_init_calls == 0);
    if (cfg_fail_call != 0U)
        assert(pwm_init_calls == 0U);
    else
        assert(pwm_init_calls == 1U);
    assert(adc_init_calls[0] == 1U && adc_init_calls[1] == 1U);
}

static void step(uint32_t delta)
{
    now_ms += delta;
    body_demo_run(now_ms);
}

static void inject(unsigned port, uint32_t stamp, const can_msg_t *frame)
{
    assert(port <= 1U && can_receive[port]);
    const uint32_t saved_now = now_ms;
    now_ms = stamp;
    can_msg_t copy = *frame;
    if (port == 0U)
        can_receive[port](&can0, &copy);
    else
        can_receive[port](&can1, &copy);
    now_ms = saved_now;
}

static can_msg_t lamp(unsigned wire, unsigned tag)
{
    const can_msg_t msg = {.id = 0x120U, .dlc = 6U,
        .data = {(uint8_t)wire, (uint8_t)tag, 0xF4, 0x01, 0xFA, 0x00}};
    return msg;
}
static void lamp_rx(unsigned wire, unsigned tag)
{
    const can_msg_t msg = lamp(wire, tag);
    inject(0, now_ms, &msg);
}
static void auth_rx(unsigned allow)
{
    const can_msg_t msg = {.id = 0x220U, .dlc = 2U,
        .data = {(uint8_t)allow, 0x11}};
    inject(1, now_ms, &msg);
}
static void rgb_rx(unsigned mode, unsigned r, unsigned g, unsigned b)
{
    const can_msg_t msg = {.id = 0x221U, .dlc = 8U,
        .data = {(uint8_t)mode, (uint8_t)r, (uint8_t)g, (uint8_t)b,
        0xF4, 0x01, 0xFA, 0x00}};
    inject(1, now_ms, &msg);
}

static void endpoint(int r, int g, int b)
{
    assert(led_level[0] == r && led_level[1] == g && led_level[2] == b);
}
static void rgb_endpoint(int r, int g, int b)
{
    assert(pwm_level[0] == r && pwm_level[1] == g && pwm_level[2] == b);
}
static void key_press(unsigned index)
{
    key_level[index] = 1;
    step(1);
    step(20);
}
static void key_release(unsigned index)
{
    key_level[index] = 0;
    step(1);
    step(20);
}
static void arm_keys(void)
{
    step(1);
    step(20);
}

static app_signal_status_t lamp_status(uint32_t *tag)
{
    app_signal_status_t status;
    (void)app_signal_read_lamp_cmd_tag(tag, &status);
    return status;
}

static void assert_status_eq(app_signal_status_t old, app_signal_status_t cur)
{
    assert(old.valid == cur.valid && old.generation == cur.generation &&
           old.updated_ms == cur.updated_ms);
}

static void assert_lamp_group(uint32_t expected_tag, app_signal_status_t expected)
{
    app_lamp_cmd_red_request_t red;
    app_lamp_cmd_green_request_t green;
    app_lamp_cmd_blue_request_t blue;
    uint32_t value;
    app_signal_status_t measured;

    assert(app_signal_read_lamp_cmd_red_request(&red, &measured) && red == APP_LAMP_CMD_RED_REQUEST_OFF);
    assert_status_eq(expected, measured);
    assert(app_signal_read_lamp_cmd_green_request(&green, &measured) && green == APP_LAMP_CMD_GREEN_REQUEST_OFF);
    assert_status_eq(expected, measured);
    assert(app_signal_read_lamp_cmd_blue_request(&blue, &measured) && blue == APP_LAMP_CMD_BLUE_REQUEST_ON);
    assert_status_eq(expected, measured);
    assert(app_signal_read_lamp_cmd_tag(&value, &measured) && value == expected_tag);
    assert_status_eq(expected, measured);
    assert(app_signal_read_lamp_cmd_period_ms(&value, &measured) && value == 500U);
    assert_status_eq(expected, measured);
    assert(app_signal_read_lamp_cmd_on_ms(&value, &measured) && value == 250U);
    assert_status_eq(expected, measured);
}

static size_t count_frames(uint32_t id, unsigned port)
{
    size_t count = 0;
    for (size_t i = 0; i < trace_n; ++i)
        if (trace[i].port == port && trace[i].frame.id == id)
            ++count;
    return count;
}

static can_msg_t last_frame(uint32_t id, unsigned port)
{
    for (size_t i = trace_n; i > 0; --i)
        if (trace[i - 1].port == port && trace[i - 1].frame.id == id)
            return trace[i - 1].frame;
    assert(!"no frame matching ID");
    return (can_msg_t){0};
}

static void enter_remote(void)
{
    arm_keys();
    key_press(KEY_S4);
    app_button_selected_mode_t selected;
    assert(app_signal_read_button_selected_mode(&selected, NULL));
    assert(selected == APP_BUTTON_SELECTED_MODE_REMOTE);
    endpoint(0, 0, 0);
}

static void permit_baseline(void)
{
    auth_rx(2);
    lamp_rx(0x10U, 12U);
    rgb_rx(1, 99U, 98U, 97U);
    step(1);
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
}

static void test_authority(void)
{
    init_at(0);
    enter_remote();
    permit_baseline();

    lamp_rx(1, 21); /* A: red, distinct tag. */
    rgb_rx(1, 10, 20, 30);
    step(1);
    endpoint(1, 0, 0);
    rgb_endpoint(10, 20, 30);
    uint32_t tag;
    app_signal_status_t a = lamp_status(&tag);
    assert(a.valid && tag == 21);

    lamp_rx(4, 22); /* B already queued when CAN1 loses authority. */
    auth_rx(1);
    auth_rx(2); /* DENY->ALLOW in one RX batch, zero elapsed must still latch. */
    step(0);
    endpoint(1, 0, 0); /* no APP breath at zero elapsed */
    step(1);
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
    auth_rx(2); /* a repeated permit alone cannot revive A or B. */
    step(1);
    endpoint(0, 0, 0);

    lamp_rx(16, 23); /* C: blue. */
    rgb_rx(1, 30, 50, 70);
    step(1);
    endpoint(0, 0, 1);
    rgb_endpoint(30, 50, 70);
    app_signal_status_t c = lamp_status(&tag);
    assert(c.valid && tag == 23 && c.generation != a.generation);

    /* Malformed variants: freeze all grouped field values, timestamp and freshness. */
    for (unsigned i = 0; i < 7; ++i) {
        can_msg_t bad = lamp(5, 99);
        unsigned port = 0;
        switch (i) {
        case 0: bad.dlc = 5; break;
        case 1: bad.dlc = 7; break;
        case 2: bad.ide = 1; break;
        case 3: bad.rtr = 1; break;
        case 4: bad.id = 0x121; break;
        case 5: bad.data[2] = 99; bad.data[3] = 0; break;
        default: port = 1; break;
        }
        inject(port, now_ms, &bad);
        step(1);
        app_signal_status_t got = lamp_status(&tag);
        assert_status_eq(c, got);
        assert(tag == 23);
        assert_lamp_group(23, c);
        endpoint(0, 0, 1);
    }
    lamp_rx(7, 24); /* red INVALID is transport-fresh, green ON still works. */
    step(1);
    endpoint(0, 1, 0);
    assert(lamp_status(&tag).valid && tag == 24);

    /* CAN0 authority-independent local branch: no frame can change local latch. */
    key_release(KEY_S4);
    key_press(KEY_S4);
    endpoint(0, 0, 0);
    key_press(KEY_S2);
    endpoint(1, 0, 0);
    auth_rx(1);
    lamp_rx(16, 25);
    step(1);
    endpoint(1, 0, 0);
    printf("authority A=21 B=22 C=23 malformed=7 local=1\n");
}

static void test_timeouts(void)
{
    init_at(UINT32_MAX - 25U);
    enter_remote(); /* settle across tick zero */
    permit_baseline();
    can_msg_t m = lamp(1, 30);
    inject(0, now_ms - 198U, &m); /* received age199 at next run */
    step(1);
    endpoint(1, 0, 0);
    uint32_t tag;
    app_signal_status_t status = lamp_status(&tag);
    assert(status.valid && tag == 30);
    step(1); /* exact received age200 */
    endpoint(0, 0, 0);
    assert(!lamp_status(&tag).valid);
    m = lamp(4, 31);
    inject(0, now_ms - 199U, &m); /* exact age200 on dispatch */
    step(1);
    endpoint(0, 0, 0);
    assert(!lamp_status(&tag).valid);
    inject(0, now_ms, &m);
    step(1);
    endpoint(0, 1, 0);
    assert(lamp_status(&tag).valid && tag == 31);

    auth_rx(2);
    step(1);
    const uint32_t auth_at = now_ms - 1U;
    step(100);
    lamp_rx(16, 32);
    rgb_rx(1, 11, 22, 33);
    step(1);
    endpoint(0, 0, 1);
    step(auth_at + 299U - now_ms);
    endpoint(0, 0, 1);
    rgb_endpoint(11, 22, 33);
    step(1);
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
    auth_rx(2);
    step(1);
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
    printf("timeout wrap age199/200 authority299/300\n");
}

static void test_port_loss(unsigned port, bool tx_only, bool epoch, bool zero)
{
    init_at(100);
    enter_remote();
    permit_baseline();
    lamp_rx(1, 50);
    rgb_rx(1, 10, 20, 30);
    step(1);
    endpoint(1, 0, 0);
    rgb_endpoint(10, 20, 30);
    if (tx_only) {
        /* Guarantee a real queued TX item. Trigger only the TX-stage status sample. */
        can_msg_t study = {.id = 0x555U, .dlc = 1U, .data = {0xF0}};
        assert(canif_send(port, &study) == CANIF_TX_ACCEPTED);
        uint32_t elapsed = 0U;
        unsigned injected_status_call = status_count[port] + 1U;
        if (!zero) {
            elapsed = 1U;
            ++injected_status_call;
        }
        if (epoch)
            status_epoch_call[port] = injected_status_call;
        else
            status_fail_call[port] = injected_status_call;
        step(elapsed);
        assert(status_count[port] == injected_status_call);
        endpoint(1, 0, 0); /* last completed APP result, not instant hardware cancellation */
    }
    else if (epoch)
        ++statuses[port].bus_off_generation; /* active with short generation gap */
    else
        statuses[port].state = CAN_NODE_BUS_OFF;

    lamp_rx(4, 51);
    if (port == 1U) {
        auth_rx(2);
        rgb_rx(1, 91, 92, 93);
    }
    step(1);
    endpoint(0, 0, 0);
    if (port == 0U)
        rgb_endpoint(10, 20, 30);
    else
        rgb_endpoint(0, 0, 0);

    if (!tx_only && !epoch) {
        statuses[port].state = CAN_NODE_ERROR_ACTIVE;
        step(1);
    }
    if (port == 1U) {
        auth_rx(2);
        lamp_rx(16, 52);
        rgb_rx(1, 51, 52, 53);
        step(1);
        endpoint(0, 0, 0);
        rgb_endpoint(0, 0, 0);
    }
    lamp_rx(4, 53);
    rgb_rx(1, 31, 32, 33);
    step(1);
    endpoint(0, 1, 0);
    rgb_endpoint(31, 32, 33);
    printf("port=%u tx_only=%d epoch=%d lost-old/fresh-pass\n", port, tx_only, epoch);
}

static void test_inputs_outputs(void)
{
    /* Held input is not a synthetic press, including across tick wrap. */
    key_level[0] = 1;
    init_at(UINT32_MAX - 32U);
    step(1);
    step(20);
    endpoint(0, 0, 0);
    assert(count_frames(0x181U, 0) == 0);
    key_level[0] = 0;
    step(1);
    step(19);
    endpoint(0, 0, 0);
    step(1);
    assert(count_frames(0x181U, 0) == 0);
    key_level[0] = 1;
    step(1);
    step(19);
    endpoint(0, 0, 0);
    led_reject_once[0] = 1;
    led_read_override[0] = 0;
    step(1);
    endpoint(0, 0, 0);
    assert(count_frames(0x181U, 0) == 1);
    can_msg_t event = last_frame(0x181U, 0);
    assert(event.dlc == 6U && event.data[0] == 4U && event.data[1] == 1U);
    uint32_t at = (uint32_t)event.data[2] | ((uint32_t)event.data[3] << 8U) |
              ((uint32_t)event.data[4] << 16U) | ((uint32_t)event.data[5] << 24U);
    assert(at == now_ms);
    app_lamp_state_red_applied_t applied;
    assert(app_signal_read_lamp_state_red_applied(&applied, NULL) && applied == APP_LAMP_STATE_RED_APPLIED_FAULT);
    const unsigned writes = led_calls[0];
    step(19);
    assert(led_calls[0] == writes);
    step(1);
    endpoint(1, 0, 0);
    assert(led_calls[0] == writes + 1);
    app_lamp_state_red_pad_t pad;
    assert(app_signal_read_lamp_state_red_pad(&pad, NULL) && pad == APP_LAMP_STATE_RED_PAD_MISMATCH);
    step(30);
    assert(count_frames(0x181U, 0) == 1);

    key_level[0] = -1;
    step(1);
    endpoint(1, 0, 0);
    key_level[0] = 1;
    step(40);
    assert(count_frames(0x181U, 0) == 1);
    key_release(0);
    assert(count_frames(0x181U, 0) == 1);
    key_press(0);
    assert(count_frames(0x181U, 0) == 2);
    endpoint(0, 0, 0);
    printf("input held-at-boot debounce wrap fault recover GPIO acceptance/pad\n");
}

static void analog_expected(unsigned pot1_mv, unsigned pot2_mv, unsigned vbat_mv,
                unsigned q1, unsigned q2, unsigned qv)
{
    uint16_t one, two, supply;
    app_analog_pot1_quality_t one_q;
    app_analog_pot2_quality_t two_q;
    app_analog_vbat_quality_t vbat_q;
    assert(app_signal_read_analog_pot1_mv(&one, NULL) && one == pot1_mv);
    assert(app_signal_read_analog_pot2_mv(&two, NULL) && two == pot2_mv);
    assert(app_signal_read_analog_vbat_mv(&supply, NULL) && supply == vbat_mv);
    assert(app_signal_read_analog_pot1_quality(&one_q, NULL) && (unsigned)one_q == q1);
    assert(app_signal_read_analog_pot2_quality(&two_q, NULL) && (unsigned)two_q == q2);
    assert(app_signal_read_analog_vbat_quality(&vbat_q, NULL) && (unsigned)vbat_q == qv);
}

static void test_analog(void)
{
    init_at(UINT32_MAX - 30U);
    step(10);
    analog_expected(65535, 65535, 65535, 0, 0, 0);
    scans[0] = UINT32_MAX;
    scans[1] = 100;
    step(10);
    analog_expected(2500, 1000, 12000, 1, 1, 1);
    rgb_endpoint(50, 0, 0);

    /* Keep instance 1 fresh while 0 goes stale. */
    scans[1] = 101;
    step(10);
    analog_expected(2500, 1000, 12000, 1, 1, 1);
    step(9);
    analog_expected(2500, 1000, 12000, 1, 1, 1);
    step(1);
    analog_expected(65535, 1000, 65535, 2, 1, 2);
    rgb_endpoint(0, 0, 0);

    scans[0] = 0;
    scans[1] = 102;
    pot1 = -1.0f;
    pot2 = 1.667f;
    step(10);
    analog_expected(65535, 1667, 12000, 3, 1, 1);
    pot1 = 5.0f;
    step(10);
    analog_expected(65535, 1667, 12000, 3, 1, 1);
    scans[0] = 1;
    scans[1] = 103;
    step(10);
    analog_expected(5000, 1667, 12000, 1, 1, 1);
    rgb_endpoint(0, 100, 0);

    adc_ioctl_result[1] = -1;
    step(10);
    analog_expected(5000, 65535, 12000, 1, 3, 1);
    adc_ioctl_result[1] = 0;
    scans[0] = 2;
    scans[1] = 104;
    step(10);
    analog_expected(5000, 65535, 12000, 1, 3, 1);
    scans[1] = 105;
    pot2 = 3.334f;
    step(10);
    analog_expected(5000, 3334, 12000, 1, 1, 1);
    rgb_endpoint(0, 0, 100);

    scans[0] = 3;
    scans[1] = 106;
    pot1 = 0.025f;
    pot2 = 1.666f;
    vbat = 21.740f;
    step(10);
    analog_expected(25, 1666, 21740, 1, 1, 1);
    rgb_endpoint(1, 0, 0);
    scans[0] = 4;
    scans[1] = 107;
    pot1 = 0.024f;
    pot2 = 3.333f;
    step(10);
    analog_expected(24, 3333, 21740, 1, 1, 1);
    rgb_endpoint(0, 0, 0);

    scans[0] = 5;
    scans[1] = 108;
    pot1 = NAN;
    pot2 = INFINITY;
    vbat = 21.741f;
    step(10);
    analog_expected(65535, 65535, 65535, 3, 3, 3);
    pot1 = 5.001f;
    pot2 = 0.0f;
    vbat = 12.0f;
    step(10);
    analog_expected(65535, 65535, 65535, 3, 3, 3);
    scans[0] = 6;
    scans[1] = 109;
    step(10);
    analog_expected(65535, 0, 12000, 3, 1, 1);
    rgb_endpoint(0, 0, 0);
    printf("ADC scan wrap/stale=20/failure/old-scan/recover and PWM independent\n");
}

static void test_unready(void)
{
    pwm_init_result = -1;
    adc_init_result[0] = -1;
    adc_init_result[1] = -1;
    can_init_result = -1;
    init_at(0);
    arm_keys();
    key_press(KEY_S2);
    endpoint(1, 0, 0);
    assert(!can_receive[0] && !can_receive[1] && trace_n == 0);
    assert(can_cb_install[0] == 0 && can_cb_install[1] == 0);
    for (unsigned i = 0; i < COUNT_OF(pwm_calls); ++i)
        assert(!pwm_calls[i]);
    assert(!reads_calls[0] && !reads_calls[1] && !scans_calls[0] && !scans_calls[1]);
    analog_expected(65535, 65535, 65535, 3, 3, 3);
    app_heartbeat_can0_state_t can_state;
    assert(app_signal_read_heartbeat_can0_state(&can_state, NULL) && can_state == APP_HEARTBEAT_CAN0_STATE_UNREADY);
    uint8_t applied;
    assert(app_signal_read_rgb_state_red_applied(&applied, NULL) && applied == 255U);
    app_rgb_state_red_quality_t q;
    assert(app_signal_read_rgb_state_red_quality(&q, NULL) && q == APP_RGB_STATE_RED_QUALITY_FAILED);
    uint16_t rejected;
    assert(app_signal_read_heartbeat_event_reject_count(&rejected, NULL) && rejected == 1U);
    printf("startup failure preserves local GPIO; PWM and ADC unready not accessed\n");
}

static void test_pwm_fault(void)
{
    init_at(0);
    step(10);
    scans[0] = 1;
    scans[1] = 1;
    pwm_reject_next[0] = 2; /* fails requested duty and zero fallback; other channels accepted */
    step(10);
    uint8_t applied;
    assert(app_signal_read_rgb_state_red_applied(&applied, NULL) && applied == 255U);
    assert(app_signal_read_rgb_state_green_applied(&applied, NULL) && applied == 0U);
    assert(app_signal_read_rgb_state_blue_applied(&applied, NULL) && applied == 0U);
    app_rgb_state_red_quality_t r;
    app_rgb_state_green_quality_t g;
    assert(app_signal_read_rgb_state_red_quality(&r, NULL) && r == APP_RGB_STATE_RED_QUALITY_FAILED);
    assert(app_signal_read_rgb_state_green_quality(&g, NULL) && g == APP_RGB_STATE_GREEN_QUALITY_SAFE_OFF);
    const unsigned calls = pwm_calls[0];
    scans[0] = 2;
    scans[1] = 2;
    step(19);
    assert(pwm_calls[0] == calls);
    step(1);
    rgb_endpoint(50, 0, 0);
    printf("PWM path independent fallback acceptance and 20ms retry\n");
}

static void test_event_queue(void)
{
    init_at(0);
    arm_keys();
    send_result[0] = CAN_SEND_BUSY;
    key_press(KEY_S2);
    assert(canif_tx_pending(canif_find(&can0)) != 0U);
    assert(count_frames(0x181U, 0) == 0);
    uint16_t rejected;
    assert(app_signal_read_heartbeat_event_reject_count(&rejected, NULL) && rejected == 0U);
    send_result[0] = CAN_SEND_OK;
    step(0);
    assert(count_frames(0x181U, 0) == 1);
    endpoint(1, 0, 0);

    send_result[0] = CAN_SEND_BUSY;
    can_msg_t dummy = {.id = 0x555U, .dlc = 1U, .data = {0x78}};
    unsigned fill = 0;
    while (canif_send(0, &dummy) == CANIF_TX_ACCEPTED) {
        ++fill;
        assert(fill < 100U);
    }
    assert(fill != 0);
    uint8_t seq;
    uint32_t stamp;
    assert(app_signal_read_button_event_seq(&seq, NULL) && seq == 1u);
    assert(app_signal_read_button_event_at_ms(&stamp, NULL));
    key_release(KEY_S2); /* one event rejected by software queue; not an automatic retry */
    assert(app_signal_read_heartbeat_event_reject_count(&rejected, NULL) && rejected == 1U);
    send_result[0] = CAN_SEND_OK;
    uint32_t retained;
    assert(app_signal_read_button_event_seq(&seq, NULL) && seq == 1u);
    assert(app_signal_read_button_event_at_ms(&retained, NULL) && retained == stamp);
    assert(can0_button_event.occurrence_seq == 1u);
    for (unsigned i = 0; i < fill + 2; ++i)
        step(0);
    assert(count_frames(0x181U, 0) == 1);
    key_press(KEY_S2);
    assert(count_frames(0x181U, 0) == 2);
    const can_msg_t accepted = last_frame(0x181U, 0);
    assert(accepted.data[0] == 4U && accepted.data[1] == 3U);

    /* Offline rejection must not be retried; local assertion independent. */
    statuses[0].state = CAN_NODE_BUS_OFF;
    key_release(KEY_S2);
    assert(app_signal_read_heartbeat_event_reject_count(&rejected, NULL) && rejected == 2U);
    statuses[0].state = CAN_NODE_ERROR_ACTIVE;
    step(1);
    assert(count_frames(0x181U, 0) == 2);
    key_press(KEY_S2);
    assert(count_frames(0x181U, 0) == 3);
    assert(last_frame(0x181U, 0).data[1] == 5U);
    printf("event TX request once queue full/offline reject/drop=%u\n", rejected);
}


static void test_periodic_and_blink(void)
{
    init_at(0);
    enter_remote();
    permit_baseline();
    can_msg_t m = lamp(0x16U, 60U); /* red BLINK, green ON, blue ON */
    m.data[2] = 100;
    m.data[3] = 0;
    m.data[4] = 30;
    lamp_rx(3, 59);
    inject(0, now_ms, &m);
    step(1);
    endpoint(1, 1, 1);
    const uint32_t phase_ref = now_ms;
    step(29);
    endpoint(1, 1, 1);
    inject(0, now_ms, &m); /* same command does not reset the oscillator */
    step(1);
    endpoint(0, 1, 1);
    assert(now_ms == phase_ref + 30U);

    m.data[0] = 0x1AU; /* red/green BLINK, both phase restart together */
    inject(0, now_ms, &m);
    step(1);
    endpoint(1, 1, 1);
    step(30);
    endpoint(0, 0, 1);

    m.data[4] = 101; /* wire-valid but policy-invalid: only BLINK channels turn off */
    inject(0, now_ms, &m);
    step(1);
    endpoint(0, 0, 1);
    app_lamp_state_quality_t q;
    assert(app_signal_read_lamp_state_quality(&q, NULL));
    assert(q == APP_LAMP_STATE_QUALITY_POLICY_INVALID);

    m.data[0] = 0x07U; /* legal INVALID red + green ON */
    inject(0, now_ms, &m);
    step(1);
    endpoint(0, 1, 0);
    assert(app_signal_read_lamp_state_quality(&q, NULL));
    assert(q == APP_LAMP_STATE_QUALITY_FRESH);
    assert(count_frames(0x180U, 0) != 0);
    assert(count_frames(0x280U, 1) != 0);
    assert(count_frames(0x281U, 1) != 0);
    assert(count_frames(0x180U, 1) == 0);
    assert(count_frames(0x280U, 0) == 0);
    assert(last_frame(0x180U, 0).dlc == 6U);
    assert(last_frame(0x280U, 1).dlc == 8U);
    assert(last_frame(0x281U, 1).dlc == 7U);
    printf("periodic identities + shared blink + legal INVALID vs policy rejection\n");
}

static void test_event_partial(void)
{
    init_at(0);
    arm_keys();
    uint8_t seq;
    app_button_event_t bad = {.button_event_id = APP_BUTTON_EVENT_ID_INVALID};

    assert(!app_signal_request_button_event(NULL));
    assert(!app_signal_request_button_event(&bad));
    assert(!app_signal_read_button_event_seq(&seq, NULL));
    fail_event_action = true;
    key_press(KEY_S2);
    assert(!app_signal_read_button_event_seq(&seq, NULL));
    assert(!fail_event_action); /* the generated request rejected a malformed action */
    assert(count_frames(0x181U, 0) == 0U);
    uint16_t rejects;
    assert(app_signal_read_heartbeat_event_reject_count(&rejects, NULL) && rejects == 1U);
    endpoint(1, 0, 0); /* local action accepted, only telemetry event rejected */
    step(100);
    assert(count_frames(0x181U, 0) == 0U);
    key_release(KEY_S2);
    assert(count_frames(0x181U, 0) == 1U);
    can_msg_t msg = last_frame(0x181U, 0);
    assert(msg.data[0] == 0U && msg.data[1] == 2U);
    assert(app_signal_read_button_event_seq(&seq, NULL) && seq == 2u);
    assert(!app_signal_request_button_event(&bad));
    assert(app_signal_read_button_event_seq(&seq, NULL) && seq == 2u);
    /* 没有本次事件时，绕过应用层请求也不能重发上一次的载荷。 */
    assert(!DbcComm_SendByIndex(&dbc_can0, 1u));
    assert(count_frames(0x181U, 0) == 1U);
    /* 禁发发生在打包回调之前。重新使能不能补发，也不能阻止下一次请求。 */
    app_button_event_t edge = {
        .button_event_id = APP_BUTTON_EVENT_ID_S4,
        .button_event_action = APP_BUTTON_EVENT_ACTION_PRESS,
        .button_event_seq = UINT8_MAX,
        .button_event_at_ms = UINT32_MAX
    };
    dbc_can0_bind_enable_tx(false);
    assert(!app_signal_request_button_event(&edge));
    assert(app_signal_read_button_event_seq(&seq, NULL) && seq == 2u);
    dbc_can0_bind_enable_tx(true);
    step(0);
    assert(count_frames(0x181U, 0) == 1U);
    assert(app_signal_request_button_event(&edge));
    edge.button_event_seq = 0u;
    edge.button_event_at_ms = 0u;
    step(0);
    msg = last_frame(0x181U, 0);
    const uint8_t maximum[] = {6u, 255u, 255u, 255u, 255u, 255u};
    assert(msg.dlc == sizeof(maximum));
    assert(memcmp(msg.data, maximum, sizeof(maximum)) == 0);
    assert(app_signal_request_button_event(&edge));
    step(0);
    assert(count_frames(0x181U, 0) == 3u);
    assert(app_signal_read_button_event_seq(&seq, NULL) && seq == 0u);
    printf("invalid event action: one reject, no partial publish, independent next edge\n");
}

static void test_adc_isolated(unsigned failed)
{
    adc_init_result[failed] = -1;
    init_at(0);
    step(10);
    scans[0] = 1U;
    scans[1] = 1U;
    step(10);
    assert(reads_calls[failed] == 0U && scans_calls[failed] == 0U);
    if (failed == 0U)
        analog_expected(65535, 1000, 65535, 3, 1, 3);
    else
        analog_expected(2500, 65535, 12000, 1, 3, 1);
    rgb_endpoint(0, 0, 0);
    printf("ADC instance %u rejected, healthy ADC still measures\n", failed);
}

static void test_remote_fence(void)
{
    init_at(0);
    arm_keys();
    key_level[KEY_S4] = 1;
    step(1);
    step(19);
    lamp_rx(1, 71);
    auth_rx(2);
    rgb_rx(1, 80, 90, 100);
    step(1); /* final S4 edge, new selection fences/invalidate all earlier RX */
    endpoint(0, 0, 0);
    rgb_endpoint(0, 0, 0);
    uint32_t tag;
    assert(!lamp_status(&tag).valid);
    app_authority_permit_t permit;
    assert(!app_signal_read_authority_permit(&permit, NULL));
    auth_rx(2);
    lamp_rx(4, 72); /* same-grant batch: baseline only */
    step(1);
    endpoint(0, 0, 0);
    lamp_rx(16, 73);
    step(1);
    endpoint(0, 0, 1);
    printf("S4 local-to-remote captures only fresh commands after armed boundary\n");
}


static void test_pwm_pin_fail(unsigned pin)
{
    cfg_fail_call = pin + 1U;
    init_at(0);
    assert(cfg_calls >= cfg_fail_call && pwm_init_calls == 0U);
    arm_keys();
    scans[0] = 1U;
    scans[1] = 1U;
    step(10);
    key_press(KEY_S2);
    endpoint(1, 0, 0);
    assert(count_frames(0x181U, 0) == 1U);
    assert(can_cb_install[0] == 1U && can_cb_install[1] == 1U);
    for (unsigned i = 0; i < COUNT_OF(pwm_calls); ++i)
        assert(pwm_calls[i] == 0U);
    uint8_t r, g, b;
    app_rgb_state_red_quality_t qr;
    app_rgb_state_green_quality_t qg;
    app_rgb_state_blue_quality_t qb;
    assert(app_signal_read_rgb_state_red_applied(&r, NULL) && r == 255U);
    assert(app_signal_read_rgb_state_green_applied(&g, NULL) && g == 255U);
    assert(app_signal_read_rgb_state_blue_applied(&b, NULL) && b == 255U);
    assert(app_signal_read_rgb_state_red_quality(&qr, NULL) && qr == APP_RGB_STATE_RED_QUALITY_FAILED);
    assert(app_signal_read_rgb_state_green_quality(&qg, NULL) && qg == APP_RGB_STATE_GREEN_QUALITY_FAILED);
    assert(app_signal_read_rgb_state_blue_quality(&qb, NULL) && qb == APP_RGB_STATE_BLUE_QUALITY_FAILED);
    printf("RGB AF failure pin=%u: no PWM access, local GPIO and CAN continue\n", pin);
}


static void test_zero_poll(void)
{
    init_at(0);
    arm_keys();
    assert(canif_tx_pending(canif_find(&can0)) == 0U);
    assert(canif_tx_pending(canif_find(&can1)) == 0U);
    const unsigned c0 = status_count[0], c1 = status_count[1];
    for (unsigned i = 0; i < 16U; ++i)
        step(0);
    assert(status_count[0] == c0 && status_count[1] == c1);
    can_msg_t probe = {.id = 0x555U, .dlc = 1U, .data = {0x00}};
    assert(canif_send(0, &probe) == CANIF_TX_ACCEPTED);
    step(0);
    assert(status_count[0] == c0 + 1U && status_count[1] == c1);
    assert(count_frames(0x555U, 0) == 1U);
    step(1);
    assert(status_count[0] > c0 + 1U && status_count[1] > c1);
    printf("same-tick RX hardware polling unchanged, queued TX samples once\n");
}

/* A software send spy records attempts (including backpressure), not wire ACKs. */
static struct {
    unsigned attempts;
    uint8_t sequence;
    DbcComm_TxResult result;
} latest_tx;

static DbcComm_TxResult observe_latest(DbcComm_CanNodeType node, const DbcComm_CanMsgType *msg,
                                        bool replaceable)
{
    if (msg->id == DBC_GENERATED_CAN0_BUTTON_STATE_FRAME_ID) {
        assert(node == DBCCOMM_NODE_0 && replaceable && msg->dlc == 2u);
        ++latest_tx.attempts;
        latest_tx.sequence = msg->data[1];
        return latest_tx.result;
    }
    return DBC_TX_ACCEPTED;
}

static void test_tx_schedule(void)
{
    app_button_state_t state = {0};
    app_signal_init();
    assert(!app_signal_set_button_state_period(50u));  /* uninitialized */
    assert(dbc_can0_bind_init(observe_latest));
    dbc_can0_bind_enable_tx(true);
    assert(!app_signal_request_latest_button_state()); /* unpublished */
    assert(app_signal_write_button_state(&state));
    DbcComm_RunTx(&dbc_can0, 1u);
    assert(latest_tx.attempts == 1u);

    DbcComm_RunTx(&dbc_can0, 99u);
    assert(app_signal_request_latest_button_state());
    assert(app_signal_request_latest_button_state());
    DbcComm_RunTx(&dbc_can0, 0u);
    assert(latest_tx.attempts == 1u);
    state.button_state_seq = 1u;
    assert(app_signal_write_button_state(&state));
    DbcComm_RunTx(&dbc_can0, 1u); /* requests plus deadline -> one latest frame */
    assert(latest_tx.attempts == 2u && latest_tx.sequence == 1u);

    latest_tx.result = DBC_TX_BUSY;
    assert(app_signal_request_latest_button_state());
    DbcComm_RunTx(&dbc_can0, 1u);
    assert(latest_tx.attempts == 3u);
    assert(app_signal_set_button_state_period(50u));
    DbcComm_RunTx(&dbc_can0, 9u);
    assert(app_signal_request_latest_button_state());
    state.button_state_seq = 2u;
    assert(app_signal_write_button_state(&state));
    latest_tx.result = DBC_TX_OFFLINE;
    DbcComm_RunTx(&dbc_can0, 1u);
    assert(latest_tx.attempts == 4u && latest_tx.sequence == 2u);
    DbcComm_RunTx(&dbc_can0, 49u);
    assert(latest_tx.attempts == 4u);
    state.button_state_seq = 3u;
    assert(app_signal_write_button_state(&state));
    latest_tx.result = DBC_TX_ACCEPTED;
    DbcComm_RunTx(&dbc_can0, 1u);
    assert(latest_tx.attempts == 5u && latest_tx.sequence == 3u);

    assert(app_signal_set_button_state_period(100u));
    DbcComm_RunTx(&dbc_can0, 99u);
    assert(app_signal_set_button_state_period(100u)); /* no re-arming */
    assert(!app_signal_set_button_state_period(0u));
    assert(!app_signal_set_button_state_period(51u));
    assert(!app_signal_set_button_state_period(65586u)); /* not truncated to 50 */
    DbcComm_RunTx(&dbc_can0, 1u);
    assert(latest_tx.attempts == 6u);

    assert(app_signal_request_latest_button_state());
    dbc_can0_bind_enable_tx(false);
    assert(!app_signal_request_latest_button_state());
    assert(app_signal_set_button_state_period(50u)); /* remembers selected disabled rate */
    DbcComm_RunTx(&dbc_can0, UINT32_MAX);
    assert(latest_tx.attempts == 6u);
    dbc_can0_bind_enable_tx(true);
    DbcComm_RunTx(&dbc_can0, 1u); /* standard enable behavior */
    assert(latest_tx.attempts == 7u);
    DbcComm_RunTx(&dbc_can0, UINT32_MAX); /* one deadline, phase = 45ms */
    assert(latest_tx.attempts == 8u);
    DbcComm_RunTx(&dbc_can0, 4u);
    assert(latest_tx.attempts == 8u);
    DbcComm_RunTx(&dbc_can0, 1u);
    assert(latest_tx.attempts == 9u);

    assert(dbc_can0_bind_init(observe_latest)); /* reset to base, not last mode */
    dbc_can0_bind_enable_tx(true);
    DbcComm_RunTx(&dbc_can0, 1u);
    DbcComm_RunTx(&dbc_can0, 99u);
    assert(latest_tx.attempts == 10u);
    DbcComm_RunTx(&dbc_can0, 1u);
    assert(latest_tx.attempts == 11u);
    puts("latest TX: collision, newest-on-retry, bounded rate, disable, delay, reset");
}

static void test_tx_schedule_mode(void)
{
    init_at(UINT32_MAX - 25u);
    arm_keys();
    size_t states = count_frames(0x182u, 0);
    const size_t events = count_frames(0x181u, 0);
    key_press(KEY_S4); /* mode edge across tick wrap */
    assert(count_frames(0x181u, 0) == events + 1u);
    ++states;
    assert(count_frames(0x182u, 0) == states);
    const can_msg_t latest = last_frame(0x182u, 0);
    assert(((latest.data[0] >> 6) & 3u) == RTE_SELECTED_MODE_REMOTE);
    step(49u);
    assert(count_frames(0x182u, 0) == states);
    step(1u);
    assert(count_frames(0x182u, 0) == states + 1u);
    assert(count_frames(0x181u, 0) == events + 1u);
    puts("S4: one edge and one latest state; REMOTE has a 50 ms period");
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *which = argv[1];
    if (strcmp(which, "tx_schedule") == 0)
        test_tx_schedule();
    else if (strcmp(which, "tx_schedule_mode") == 0)
        test_tx_schedule_mode();
    else if (strcmp(which, "authority") == 0)
        test_authority();
    else if (strcmp(which, "timeouts") == 0)
        test_timeouts();
    else if (strcmp(which, "bus0") == 0)
        test_port_loss(0, false, false, true);
    else if (strcmp(which, "bus1") == 0)
        test_port_loss(1, false, false, true);
    else if (strcmp(which, "gen0") == 0)
        test_port_loss(0, false, true, true);
    else if (strcmp(which, "gen1") == 0)
        test_port_loss(1, false, true, true);
    else if (strcmp(which, "tx0") == 0)
        test_port_loss(0, true, false, true);
    else if (strcmp(which, "tx1") == 0)
        test_port_loss(1, true, false, true);
    else if (strcmp(which, "txg0") == 0)
        test_port_loss(0, true, true, true);
    else if (strcmp(which, "txg1") == 0)
        test_port_loss(1, true, true, true);
    else if (strcmp(which, "blink") == 0)
        test_periodic_and_blink();
    else if (strcmp(which, "txp0") == 0)
        test_port_loss(0, true, false, false);
    else if (strcmp(which, "txp1") == 0)
        test_port_loss(1, true, false, false);
    else if (strcmp(which, "zero_poll") == 0)
        test_zero_poll();
    else if (strcmp(which, "io") == 0)
        test_inputs_outputs();
    else if (strcmp(which, "analog") == 0)
        test_analog();
    else if (strcmp(which, "unready") == 0)
        test_unready();
    else if (strcmp(which, "pwm_failure") == 0)
        test_pwm_fault();
    else if (strcmp(which, "event_queue") == 0)
        test_event_queue();
    else if (strcmp(which, "event_partial") == 0)
        test_event_partial();
    else if (strcmp(which, "adc0_unready") == 0)
        test_adc_isolated(0);
    else if (strcmp(which, "adc1_unready") == 0)
        test_adc_isolated(1);
    else if (strcmp(which, "remote_fence") == 0)
        test_remote_fence();
    else if (strcmp(which, "pwm_pin0_fail") == 0)
        test_pwm_pin_fail(0);
    else if (strcmp(which, "pwm_pin1_fail") == 0)
        test_pwm_pin_fail(1);
    else if (strcmp(which, "pwm_pin2_fail") == 0)
        test_pwm_pin_fail(2);
    else
        assert(!"unknown scenario");
    return 0;
}

