/**
 * @file    board_io.c
 * @brief   Own the Body Demo EVB GPIO, PWM2 and ADC observations.
 * @details No CAN, RTE signal setters, debounce or lighting policy here.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
/*
 * board_io_init   -> LEDs off -> mux RGB -> PWM2 init once -> RGB off
 *                 -> ADC0/1 init (driver owns DMA)
 * board_io_sample -> buttons -> age samples -> every 10 ms read scan and voltage
 * board_io_apply  -> per-LED write/retry + pad read -> RGB set/fallback/retry
 */
#include "board_io.h"
#include "board_cfg.h"
#include "ulp/gpio.h"
#include "ulp/pwm.h"
#include "ulp/adc.h"
#include "ulp/led.h"

#define IO_COUNT          (3U)      /**< Three lamps, buttons or analog signals. */
#define ADC_SAMPLE_MS     (10U)     /**< Product sampling interval. */
#define ADC_STALE_MS      (20U)     /**< Maximum observed sample age. */
#define IO_RETRY_MS       (20U)     /**< Minimum retry interval after failure. */
#define INVALID_MV        (65535U)  /**< AnalogState unavailable encoding. */
#define UNKNOWN_DUTY      (255U)    /**< RgbState unconfirmed duty encoding. */
/* Nominal board Vref = 5 V, VBAT gain = 1/0.23 (V0.2 acceptance range). */
#define POT_MAX_VOLTS     (5.0f)    /**< Nominal POT input upper bound. */
#define VBAT_MAX_VOLTS    (21.740f) /**< Nominal VBAT upper bound in volts. */

extern const gpio_t gpio_LED_R, gpio_LED_G, gpio_LED_B;
extern const gpio_t gpio_S2, gpio_S3, gpio_S4;

/* Product-owned optional pins are deliberately absent from __gpio.
 * A global boot-time pin assertion would bypass the PWM failure gate.
 * gpio_cfg_fast resolves the object directly, without registry lookup. */
static gpio_t gpio_DEMO_RGB_R = {
    .name = "DEMO_RGB_R", .bind = "PD00", .mode = GPIO_AFPP, .afx = 4
};
static gpio_t gpio_DEMO_RGB_G = {
    .name = "DEMO_RGB_G", .bind = "PE15", .mode = GPIO_AFPP, .afx = 4
};
static gpio_t gpio_DEMO_RGB_B = {
    .name = "DEMO_RGB_B", .bind = "PE16", .mode = GPIO_AFPP, .afx = 4
};

static body_io_t io;

typedef struct {
    bool requested;
    uint32_t attempted_ms;
} lamp_write_t;

typedef struct {
    uint32_t observed_scan;
    uint32_t sampled_ms;
    bool scan_known;
} analog_sample_t;

static lamp_write_t lamp_writes[IO_COUNT];
static analog_sample_t samples[IO_COUNT];
static bool adc_ready[2];
static bool pwm_ready;
static bool pwm_failed;
static uint32_t pwm_attempt_ms;
static uint32_t last_sample_ms;
static const pwm_bus_t *const pwm_channels[IO_COUNT] = {&pwm20, &pwm26, &pwm27};

/* LED_SYS aliases LED_G. Disable the background LED writer for this product. */
void led_hwSetStatus(led_t led, led_status_t status)
{
    (void)led;
    (void)status;
}

static int lamp_write(unsigned channel, bool on)
{
    switch (channel) {
    case 0: return gpio_set_fast(LED_R, on);
    case 1: return gpio_set_fast(LED_G, on);
    default: return gpio_set_fast(LED_B, on);
    }
}

static int lamp_read(unsigned channel)
{
    switch (channel) {
    case 0: return gpio_read_fast(LED_R);
    case 1: return gpio_read_fast(LED_G);
    default: return gpio_read_fast(LED_B);
    }
}

/** @brief Record the write result, never assume the requested level took effect. */
static void set_lamp(unsigned channel, bool on, uint32_t now_ms)
{
    lamp_writes[channel].requested = on;
    lamp_writes[channel].attempted_ms = now_ms;
    if (lamp_write(channel, on) != 0) {
        io.applied[channel] = RTE_LAMP_APPLIED_FAULT;
        return;
    }

    io.applied[channel] = RTE_LAMP_APPLIED_OFF;
    if (on)
        io.applied[channel] = RTE_LAMP_APPLIED_ON;
}

/** @brief Report actual logical pad reading, with mismatch only for accepted commands. */
static void observe_pad(unsigned channel)
{
    int level = lamp_read(channel);
    if (level < 0) {
        io.pad[channel] = RTE_PAD_STATE_UNKNOWN;
        return;
    }

    bool on = level != 0;
    io.pad[channel] = RTE_PAD_STATE_OFF;
    if (on)
        io.pad[channel] = RTE_PAD_STATE_ON;

    switch (io.applied[channel]) {
    case RTE_LAMP_APPLIED_OFF:
        if (on)
            io.pad[channel] = RTE_PAD_STATE_MISMATCH;
        break;
    case RTE_LAMP_APPLIED_ON:
        if (!on)
            io.pad[channel] = RTE_PAD_STATE_MISMATCH;
        break;
    default:
        break;
    }
}

/** @brief Try all three safe levels even if one channel fails. Not an atomic output. */
static void pwm_fallback(void)
{
    for (unsigned i = 0; i < IO_COUNT; ++i) {
        io.duty[i] = UNKNOWN_DUTY;
        io.pwm[i] = RTE_PWM_QUALITY_FAILED;
        if (pwm_channels[i]->set(0) == 0) {
            io.duty[i] = 0;
            io.pwm[i] = RTE_PWM_QUALITY_SAFE_OFF;
        }
    }
}

/** @brief Apply desired PWM or request all channels off after any failed write. */
static void set_rgb(const uint8_t duty[3], uint32_t now_ms)
{
    if (!pwm_ready)
        return;

    bool force = pwm_failed;
    if (force) {
        if (now_ms - pwm_attempt_ms < IO_RETRY_MS)
            return;
    }

    pwm_attempt_ms = now_ms;
    for (unsigned i = 0; i < IO_COUNT; ++i) {
        if (!force && io.duty[i] == duty[i])
            continue;

        if (pwm_channels[i]->set(duty[i]) != 0) {
            pwm_failed = true;
            pwm_fallback();
            return;
        }

        io.duty[i] = duty[i];
        io.pwm[i] = RTE_PWM_QUALITY_ACCEPTED;
    }
    pwm_failed = false;
}

static bool rgb_init(void)
{
    /* One MFT2 owner: each alias init would reset ALL three channels. */
    if (gpio_cfg_fast(DEMO_RGB_R) != 0)
        return false;
    if (gpio_cfg_fast(DEMO_RGB_G) != 0)
        return false;
    if (gpio_cfg_fast(DEMO_RGB_B) != 0)
        return false;
    const pwm_cfg_t cfg = {.hz = 1000, .fs = 100};
    return pwm2.init(&cfg) == 0;
}

static void analog_error(unsigned channel)
{
    io.analog[channel] = RTE_ANALOG_QUALITY_ERROR;
    io.mv[channel] = INVALID_MV;
}

/** @brief Observe one channel; a new scan is required to recover from ERROR. */
static void sample_voltage(unsigned channel, const adc_t *adc, const char *name,
                           uint32_t scan, float max_volts, uint32_t now_ms)
{
    analog_sample_t *sample = &samples[channel];
    bool new_scan = false;
    if (sample->scan_known)
        new_scan = scan != sample->observed_scan;

    /* Record observed scan even if subsequent read fails. An old scan cannot
      * repair a failed sample. After a lost counter, re-establish a baseline. */
    sample->observed_scan = scan;
    sample->scan_known = true;

    float volts = adc->read(name);
    if (!(volts >= 0.0f)) {
        analog_error(channel);
        return;
    }
    if (volts > max_volts) {
        analog_error(channel);
        return;
    }
    if (!new_scan)
        return;

    sample->sampled_ms = now_ms;
    io.mv[channel] = (uint16_t)(volts * 1000.0f + 0.5f);
    io.analog[channel] = RTE_ANALOG_QUALITY_VALID;
}

/** @brief Sample ADC0 ranks using the same observed counter (not simultaneous values). */
static void sample_adc0(uint32_t now_ms)
{
    if (!adc_ready[0])
        return;
    uint32_t scan;
    if (adc0.ioctl(ADC_IOCTL_GET_DMA_SCANS, &scan) != 0) {
        samples[0].scan_known = false;
        samples[2].scan_known = false;
        analog_error(0);
        analog_error(2);
        return;
    }

    sample_voltage(0, &adc0, "AN_POT_1", scan, POT_MAX_VOLTS, now_ms);
    sample_voltage(2, &adc0, "I_AN_VBAT", scan, VBAT_MAX_VOLTS, now_ms);
}

static void sample_adc1(uint32_t now_ms)
{
    if (!adc_ready[1])
        return;
    uint32_t scan;
    if (adc1.ioctl(ADC_IOCTL_GET_DMA_SCANS, &scan) != 0) {
        samples[1].scan_known = false;
        analog_error(1);
        return;
    }

    sample_voltage(1, &adc1, "AN_POT_2", scan, POT_MAX_VOLTS, now_ms);
}

void board_io_init(uint32_t now_ms)
{
    for (unsigned i = 0; i < IO_COUNT; ++i) {
        io.button[i] = -1;
        io.mv[i] = INVALID_MV;
        io.analog[i] = RTE_ANALOG_QUALITY_NEVER;
        io.duty[i] = UNKNOWN_DUTY;
        io.pwm[i] = RTE_PWM_QUALITY_UNKNOWN;
        /* The CVM0146 DMA init resets its scan counter to zero. */
        samples[i] = (analog_sample_t){.scan_known = true};
        set_lamp(i, false, now_ms);
        observe_pad(i);
    }

    pwm_failed = false;
    pwm_ready = rgb_init();
    if (pwm_ready) {
        const uint8_t off[IO_COUNT] = {0, 0, 0};
        set_rgb(off, now_ms);
    } else {
        for (unsigned i = 0; i < IO_COUNT; ++i)
            io.pwm[i] = RTE_PWM_QUALITY_FAILED;
    }

    adc_ready[0] = board_adc0_init() == 0;
    adc_ready[1] = board_adc1_init() == 0;
    if (!adc_ready[0]) {
        analog_error(0);
        analog_error(2);
    }
    if (!adc_ready[1])
        analog_error(1);
    last_sample_ms = now_ms;
}

void board_io_sample(uint32_t now_ms)
{
    io.button[0] = gpio_read_fast(S2);
    io.button[1] = gpio_read_fast(S3);
    io.button[2] = gpio_read_fast(S4);

    for (unsigned i = 0; i < IO_COUNT; ++i) {
        if (io.analog[i] != RTE_ANALOG_QUALITY_VALID)
            continue;
        if (now_ms - samples[i].sampled_ms >= ADC_STALE_MS) {
            io.analog[i] = RTE_ANALOG_QUALITY_STALE;
            io.mv[i] = INVALID_MV;
        }
    }
    if (now_ms - last_sample_ms < ADC_SAMPLE_MS)
        return;
    last_sample_ms = now_ms;
    sample_adc0(now_ms);
    sample_adc1(now_ms);
}

void board_io_apply(const bool lamp[3], const uint8_t duty[3], uint32_t now_ms)
{
    for (unsigned i = 0; i < IO_COUNT; ++i) {
        lamp_write_t *write = &lamp_writes[i];
        if (write->requested != lamp[i])
            set_lamp(i, lamp[i], now_ms);
        else if (io.applied[i] == RTE_LAMP_APPLIED_FAULT) {
            if (now_ms - write->attempted_ms >= IO_RETRY_MS)
                set_lamp(i, lamp[i], now_ms);
        }
        observe_pad(i);
    }
    set_rgb(duty, now_ms);
}

const body_io_t *board_io_state(void)
{
    return &io;
}
