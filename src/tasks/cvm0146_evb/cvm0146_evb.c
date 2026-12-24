/**
 * @file cvm0146_evb.c
 * @brief Initialize the EVB and run communication and local control in the foreground.
 */
#include "ulp/sys.h"
#include "ulp/sys_monitor.h"
#include "profile_cvm0146.h"
#include "ulp/led.h"
#include "cvm0146_evb_cfg.h"
#include "evb_io.h"
#if CONFIG_CANIF == 1
#include "comm.h"
#endif

#if EVB_RTE_ACTIVE
#include "app_signals.h"
#endif

#if CONFIG_FLASH_NVM == 1
#include "nvm_cvm0146.h"
#endif

#if EVB_RTE_ACTIVE
static void run_load_control(bcm_lamp_t *lamp, uint32_t now_ms)
{
	app_signal_tick(now_ms);
	const bool s2_pressed = evb_s2_pressed();
	const evb_load_outputs_t outputs = load_requests_run(lamp, now_ms, s2_pressed);
	rte_io_run(now_ms, lamp->stable_pressed, outputs);
}
#else
static void show_buttons(unsigned buttons)
{
	if (buttons & EVB_S2)
		led_on(LED_R);
	else
		led_off(LED_R);

	if (buttons & EVB_S4)
		led_on(LED_B);
	else
		led_off(LED_B);

	if (!buttons)
		led_flash(LED_SYS);
	else if (buttons & EVB_S3)
		led_on(LED_G);
	else
		led_off(LED_G);
}

#endif

/* 仅前台写，供调试器读取。启动错误保留到复位，运行计数按 32 位回绕。
 * 记录任务完成不代表输入有效，不据此改变喂狗或降级条件。 */
static volatile struct {
	sys_fault_t adc_start, can_start, i2c_start;
	uint32_t clock_hz;
	uint32_t min_msp;
	sys_duration_t loop, background, feed;
#if CONFIG_FLASH_NVM == 1
	sys_duration_t nvm;
#endif
	int adc_init;
	int can_init;
	int i2c_init;
#if CONFIG_CANIF == 1
	sys_fault_t comm_start;
	sys_duration_t rx, tx;
	bool comm_attempted;
	int comm_init;
	uint32_t comm_runs;
	uint32_t max_interval_ms;
#if EVB_RTE_ACTIVE
	sys_duration_t control;
	uint32_t control_runs;
#endif
#endif
} evb_health;

/* 测量点只读取寄存器，不输出日志。MSP 最小样本不能代替整栈水位。 */
static uint32_t profile_mark(void)
{
	uint32_t sp = cvm_profile_stack();
	if (sp < evb_health.min_msp)
		evb_health.min_msp = sp;
	if (evb_health.clock_hz == 0)
		return 0;
	return cvm_profile_cycles();
}

static void profile_finish(volatile sys_duration_t *sample, uint32_t start)
{
	uint32_t end = profile_mark();
	sys_duration_sample(sample, start, end, evb_health.clock_hz);
}

int main(void)
{
	sys_init();
	evb_health.clock_hz = cvm_profile_init();
	evb_health.min_msp = cvm_profile_stack();
#if CONFIG_FLASH_NVM == 1
	cvm_nvm_init();
#endif
	evb_health.adc_init = evb_adc_init();
	if (evb_health.adc_init)
	{
		sys_fault_sample(&evb_health.adc_start, true, time_now_ms());
		sys_error("ADC initialization failed\n");
	}
#if EVB_RTE_ACTIVE
	/* 通信启动失败时，远程输入仍须无效，本地 S2 可以独立工作。 */
	app_signal_init();
	app_signal_write_reset_reason(evb_reset_reason());
#endif
	unsigned required_ports = 0;
#if CONFIG_CANIF == 1
	required_ports = comm_required_can_mask();
#endif
	const int can_start_result = evb_can_init(required_ports);
	evb_health.can_init = can_start_result;
	if (can_start_result != 0)
	{
		sys_fault_sample(&evb_health.can_start, true, time_now_ms());
		sys_error("CAN initialization failed\n");
	}
#if CONFIG_CANIF == 1
	bool communicationReady = false;
	uint32_t last_ms = time_now_ms();
	if (can_start_result == 0)
	{
		evb_health.comm_attempted = true;
		evb_health.comm_init = comm_init();
		communicationReady = evb_health.comm_init == 0;
		if (!communicationReady)
		{
			sys_fault_sample(&evb_health.comm_start, true, time_now_ms());
			sys_error("CanIf initialization failed\n");
		}
	}
#endif
	evb_health.i2c_init = evb_i2c_init();
	if (evb_health.i2c_init)
	{
		sys_fault_sample(&evb_health.i2c_start, true, time_now_ms());
		sys_error("I2C initialization failed\n");
	}
	evb_peripherals_init();
#if EVB_RTE_ACTIVE
	bcm_lamp_t lamp = {0};
#else
	unsigned previous = 0;
	show_buttons(previous);
#endif
	for (;;)
	{
		const uint32_t loop_start = profile_mark();
		uint32_t start = loop_start;
		sys_update();
		profile_finish(&evb_health.background, start);
#if CONFIG_CANIF == 1
		/* 通信和本地控制共用本轮的时间，CAN 故障不影响按键计时。 */
		const uint32_t now_ms = time_now_ms();
		const uint32_t elapsed = now_ms - last_ms;
		last_ms = now_ms;
		/* 首次间隔也包含通信及外设初始化，以便观察首次调度积压。 */
		if (elapsed > evb_health.max_interval_ms)
		{
			evb_health.max_interval_ms = elapsed;
		}
		if (communicationReady)
		{
			start = profile_mark();
			comm_rx_run(now_ms, elapsed);
			profile_finish(&evb_health.rx, start);
			if (elapsed > 0)
				comm_observe_status(now_ms);
		}
#if EVB_RTE_ACTIVE
		if (elapsed > 0)
		{
			start = profile_mark();
			run_load_control(&lamp, now_ms);
			profile_finish(&evb_health.control, start);
			++evb_health.control_runs;
		}
#endif
		if (communicationReady)
		{
			start = profile_mark();
			comm_tx_run(elapsed);
			profile_finish(&evb_health.tx, start);
			++evb_health.comm_runs;
		}
#endif
#if CONFIG_FLASH_NVM == 1
		start = profile_mark();
		cvm_nvm_update();
		profile_finish(&evb_health.nvm, start);
#endif
		start = profile_mark();
		sys_feed();
		profile_finish(&evb_health.feed, start);
#if !EVB_RTE_ACTIVE
		const unsigned buttons = evb_buttons();
		if (buttons != previous)
		{
			show_buttons(buttons);
			previous = buttons;
		}
#endif
		profile_finish(&evb_health.loop, loop_start);
	}
}
