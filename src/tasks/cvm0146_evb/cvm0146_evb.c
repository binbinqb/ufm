#include "ulp/sys.h"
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

int main(void)
{
	sys_init();
#if CONFIG_FLASH_NVM == 1
	cvm_nvm_init();
#endif
	if (evb_adc_init())
	{
		sys_error("ADC initialization failed\n");
	}
#if EVB_RTE_ACTIVE
	/* 通信启动失败时，远程输入仍须无效，本地 S2 可以独立工作。 */
	app_signal_init();
#endif
	const int canStatus = evb_can_init();
	if (canStatus != 0)
	{
		sys_error("CAN initialization failed\n");
	}
#if CONFIG_CANIF == 1
	bool communicationReady = false;
	uint32_t lastMs = time_get(0);
	if (canStatus == 0)
	{
		communicationReady = comm_init() == 0;
		if (!communicationReady)
		{
			sys_error("CanIf initialization failed\n");
		}
	}
#endif
	if (evb_i2c_init())
	{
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
		sys_update();
#if CONFIG_CANIF == 1
		/* 通信和本地控制共用本轮的时间，CAN 故障不影响按键计时。 */
		const uint32_t nowMs = time_get(0);
		const uint32_t elapsed = nowMs - lastMs;
		lastMs = nowMs;
		if (communicationReady)
		{
			comm_rx_run(nowMs, elapsed);
		}
#if EVB_RTE_ACTIVE
		if (elapsed > 0)
		{
			run_load_control(&lamp, nowMs);
		}
#endif
		if (communicationReady)
		{
			comm_tx_run(elapsed);
		}
#endif
#if CONFIG_FLASH_NVM == 1
		cvm_nvm_update();
#endif
		sys_feed();
#if !EVB_RTE_ACTIVE
		const unsigned buttons = evb_buttons();
		if (buttons != previous)
		{
			show_buttons(buttons);
			previous = buttons;
		}
#endif
	}
}
