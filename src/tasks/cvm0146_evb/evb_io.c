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
	return gpio_get_fast(S2);
}
#else
unsigned evb_buttons(void)
{
	unsigned pressed = 0;
	if (gpio_get_fast(S2))
		pressed |= EVB_S2;
	if (gpio_get_fast(S3))
		pressed |= EVB_S3;
	if (gpio_get_fast(S4))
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

static void update_red(uint32_t now_ms, bool pot_valid, uint32_t pot_permille)
{
	static bcm_lamp_t selector;
	static int applied = -1;
	bool local = bcm_lamp_step(&selector, now_ms, gpio_get_fast(S3), false);
	uint8_t duty = red_duty_pct(local, pot_valid, pot_permille);

	if (local)
		app_signal_write_button_s3_pressed(APP_BUTTON_S3_PRESSED_PRESSED);
	else
		app_signal_write_button_s3_pressed(APP_BUTTON_S3_PRESSED_RELEASED);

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
	if (duty == 0)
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
	valid = pot_value(adc0.read("AN_POT_1"), &pot1);
	if (valid)
		app_signal_write_pot1_permille(pot1);
#endif
#if CONFIG_DRIVER_ADC0 == 1 && CONFIG_DRIVER_ADC1 == 1
	float vbat = adc0.read("I_AN_VBAT");
	uint32_t pot2 = 0;
	bool pot2_valid = pot_value(adc1.read("AN_POT_2"), &pot2);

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

/* 每轮写负载并回读 → 每隔至少 10 ms 采样一次，延迟后不补采。 */
void rte_io_run(uint32_t now_ms, bool s2_pressed, evb_load_outputs_t outputs)
{
	static uint32_t last_sample;
	gpio_set_fast(LED_R, outputs.load0);
	gpio_set_fast(LED_G, outputs.load1);
	gpio_set_fast(LED_B, outputs.load2);

	/* 状态报文使用引脚回读值，不能直接用控制请求代替。 */
	if (gpio_get_fast(LED_R)) {
		app_signal_write_load0_state(APP_LOAD0_STATE_ON);
		app_signal_write_load0_duty_pct(100);
	} else {
		app_signal_write_load0_state(APP_LOAD0_STATE_OFF);
		app_signal_write_load0_duty_pct(0);
	}
	if (gpio_get_fast(LED_G)) {
		app_signal_write_load1_state(APP_LOAD1_STATE_ON);
		app_signal_write_load1_duty_pct(100);
	} else {
		app_signal_write_load1_state(APP_LOAD1_STATE_OFF);
		app_signal_write_load1_duty_pct(0);
	}
	if (gpio_get_fast(LED_B)) {
		app_signal_write_load2_state(APP_LOAD2_STATE_ON);
		app_signal_write_load2_duty_pct(100);
	} else {
		app_signal_write_load2_state(APP_LOAD2_STATE_OFF);
		app_signal_write_load2_duty_pct(0);
	}
	app_signal_write_current_validity(APP_CURRENT_VALIDITY_NOSENSOR);
	app_signal_write_state_counter(now_ms / 20u & 255u);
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
