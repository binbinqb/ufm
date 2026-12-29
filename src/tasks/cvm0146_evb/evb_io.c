#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/led.h"
#include "cvm0146_evb_cfg.h"
#include "evb_io.h"

/* 引脚只在板级配置中注册一次。这里使用同一组逻辑电平。 */
extern const gpio_t gpio_LED_R, gpio_LED_G, gpio_LED_B;
extern const gpio_t gpio_S2, gpio_S3, gpio_S4;

#if EVB_RTE_ACTIVE
bool evb_s2_pressed(void)
{
	/* A failed read must not request a local override. */
	return gpio_read_fast(S2) > 0;
}
#else
unsigned evb_buttons(void)
{
	unsigned pressed = 0;
	if (gpio_read_fast(S2) > 0)
		pressed |= EVB_S2;
	if (gpio_read_fast(S3) > 0)
		pressed |= EVB_S3;
	if (gpio_read_fast(S4) > 0)
		pressed |= EVB_S4;
	return pressed;
}
#endif

void led_hwSetStatus(led_t led, led_status_t status)
{
	switch (led) {
	case LED_R: gpio_set_fast(LED_R, status); break;
	case LED_G: gpio_set_fast(LED_G, status); break;
	case LED_B: gpio_set_fast(LED_B, status); break;
	default: break;
	}
}

#if EVB_RTE_ACTIVE
#include "app_signals.h"
#include "ulp/adc.h"
#include "ulp/sys_monitor.h"
#include "ulp/pwm.h"

#if CONFIG_DRIVER_PWM2 == 1
static volatile sys_fault_t pwm_write_fault;

/* A failed read gives neither owner permission. Qualify the first good
 * sample for a full debounce interval; a changed level restarts that timer. */
static bool read_red_selector(uint32_t now_ms, bool *local)
{
	static bcm_lamp_t selector;
	static enum { SELECTOR_READY, SELECTOR_UNREADABLE, SELECTOR_QUALIFYING } phase;
	int level = gpio_read_fast(S3);
	if (level < 0) {
		phase = SELECTOR_UNREADABLE;
		return false;
	}
	bool pressed = level > 0;
	if (phase == SELECTOR_UNREADABLE) {
		selector.sampled_pressed = pressed;
		selector.changed_ms = now_ms;
		phase = SELECTOR_QUALIFYING;
	}
	bool stable = bcm_lamp_step(&selector, now_ms, pressed, false);
	if (phase == SELECTOR_QUALIFYING && now_ms - selector.changed_ms < BCM_LOCAL_DEBOUNCE_MS)
		return false;
	phase = SELECTOR_READY;
	*local = stable;
	return true;
}

static void update_red(uint32_t now_ms, bool pot_valid, uint32_t pot_permille)
{
	static int applied = -1;
	bool local = false;
	bool selector_valid = read_red_selector(now_ms, &local);
	uint8_t duty = 0;
	/* S3 is a one-bit DBC field: retain the last valid button value on error. */
	if (selector_valid) {
		duty = red_duty_pct(local, pot_valid, pot_permille);
		if (local)
			app_signal_write_button_s3_pressed(APP_BUTTON_S3_PRESSED_PRESSED);
		else
			app_signal_write_button_s3_pressed(APP_BUTTON_S3_PRESSED_RELEASED);
	}

	/* 写失败时尝试关灯。下次即使请求相同，也要重新写入。 */
	if (duty != applied) {
		int result = pwm20.set(duty);
		/* 尝试关灯成功也不能证明原请求已执行。 */
		sys_fault_sample(&pwm_write_fault, result != 0, now_ms);
		if (result != 0) {
			(void)pwm20.set(0);
			applied = -1;
			app_signal_write_led_rgb_mode(APP_LED_RGB_MODE_INVALID);
			app_signal_write_led_rgb_red_pct(0.0f);
			return;
		}
		applied = duty;
	}

	/* 反馈驱动接受的占空比，板上没有亮度传感器。 */
	app_signal_write_led_rgb_red_pct(duty);
	if (!selector_valid)
		app_signal_write_led_rgb_mode(APP_LED_RGB_MODE_INVALID);
	else if (duty == 0)
		app_signal_write_led_rgb_mode(APP_LED_RGB_MODE_OFF);
	else
		app_signal_write_led_rgb_mode(APP_LED_RGB_MODE_MANUAL);
}
#endif

#if CONFIG_DRIVER_ADC0 == 1
static volatile sys_fault_t adc_sample_fault;

static bool pot_value(float volts, uint32_t *permille)
{
	/* 只有读数在量程内才转整数，NaN 也会被拒绝。 */
	if (volts >= 0.0f && volts <= EVB_ADC_VREF) {
		*permille = (uint32_t)(volts * 1000.0f / EVB_ADC_VREF + 0.5f);
		return true;
	}
	return false;
}
#endif

static void sample_analog(uint32_t now_ms)
{
#if CONFIG_DRIVER_ADC0 == 1 || CONFIG_DRIVER_PWM2 == 1
	uint32_t pot1 = 0;
	bool valid = false;
#endif
#if CONFIG_DRIVER_ADC0 == 1
	valid = pot_value(adc_read(&adc0, "AN_POT_1"), &pot1);
	if (valid)
		app_signal_write_pot1_permille(pot1);
#endif
#if CONFIG_DRIVER_ADC0 == 1 && CONFIG_DRIVER_ADC1 == 1
	float vbat = adc_read(&adc0, "I_AN_VBAT");
	uint32_t pot2 = 0;
	bool pot2_valid = pot_value(adc_read(&adc1, "AN_POT_2"), &pot2);

	/* 整组有效才更新电压和 POT2。POT1 单独参与调光。 */
	bool group_valid = valid && pot2_valid && vbat >= 0.0f;
	sys_fault_sample(&adc_sample_fault, !group_valid, now_ms);
	if (group_valid) {
		app_signal_write_battery_voltage(vbat);
		app_signal_write_pot2_permille(pot2);
		app_signal_write_analog_valid(APP_ANALOG_VALID_VALID);
	} else {
		app_signal_write_analog_valid(APP_ANALOG_VALID_INVALID);
	}
#else
#if CONFIG_DRIVER_ADC0 == 1
	sys_fault_sample(&adc_sample_fault, !valid, now_ms);
#endif
	app_signal_write_analog_valid(APP_ANALOG_VALID_INVALID);
#endif
#if CONFIG_DRIVER_PWM2 == 1
	update_red(now_ms, valid, pot1);
#else
	(void)now_ms;
#endif
}

/* The sampled pin is not load-current feedback. A failed read is unknown. */
static rte_load_state_t load_state(int write_result, int level)
{
	if (level < 0)
		return RTE_LOAD_STATE_INVALID;
	if (write_result != 0)
		return RTE_LOAD_STATE_FAULT;
	if (level == 0)
		return RTE_LOAD_STATE_OFF;
	return RTE_LOAD_STATE_ON;
}

/* 每轮写负载并回读 → 每隔至少 10 ms 采样一次，延迟后不补采。 */
void rte_io_run(uint32_t now_ms, bool s2_pressed, evb_load_outputs_t outputs)
{
	static uint32_t last_sample;
	int write0 = gpio_set_fast(LED_R, outputs.load0);
	int write1 = gpio_set_fast(LED_G, outputs.load1);
	int write2 = gpio_set_fast(LED_B, outputs.load2);

	int level0 = gpio_read_fast(LED_R);
	int level1 = gpio_read_fast(LED_G);
	int level2 = gpio_read_fast(LED_B);
	app_actuator_state_t state = {
		.load0_state = load_state(write0, level0),
		.load1_state = load_state(write1, level1),
		.load2_state = load_state(write2, level2),
		.state_counter = (now_ms / 20u) & 255u,
	};

	/* INVALID means no pad sample. Preserve that channel's last duty (initially zero). */
	if (level0 < 0)
		(void)app_signal_read_load0_duty_pct(&state.load0_duty_pct, NULL);
	else
		state.load0_duty_pct = 100u * (unsigned)level0;
	if (level1 < 0)
		(void)app_signal_read_load1_duty_pct(&state.load1_duty_pct, NULL);
	else
		state.load1_duty_pct = 100u * (unsigned)level1;
	if (level2 < 0)
		(void)app_signal_read_load2_duty_pct(&state.load2_duty_pct, NULL);
	else
		state.load2_duty_pct = 100u * (unsigned)level2;

	/* On rejection the previous counter and snapshot remain eligible; no retry or fabricated OFF. */
	(void)app_signal_write_actuator_state(&state);
	app_signal_write_current_validity(APP_CURRENT_VALIDITY_NOSENSOR);
	if (now_ms - last_sample < 10u)
		return;
	last_sample = now_ms;
	if (s2_pressed)
		app_signal_write_button_s2_pressed(APP_BUTTON_S2_PRESSED_PRESSED);
	else
		app_signal_write_button_s2_pressed(APP_BUTTON_S2_PRESSED_RELEASED);
	app_signal_write_uptime_ms(now_ms);
	app_signal_write_evb_alive_counter(now_ms / 1000u & 15u);
	app_signal_write_com_ready(APP_COM_READY_VALID);
	app_signal_write_operating_mode(APP_OPERATING_MODE_NORMAL);
	sample_analog(now_ms);
}
#endif
