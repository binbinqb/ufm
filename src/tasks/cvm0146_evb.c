#include "ulp/sys.h"
#include "ulp/led.h"
#include "cvm0146_evb_cfg.h"
#if CONFIG_CANIF == 1
#include "canif_cfg.h"
#if CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
#include "evb_load_requests.h"
#define EVB_RTE_ACTIVE 1
#endif
#endif

#if CONFIG_FLASH_NVM == 1
#include "../mid/nvm/nvm_cvm0146.h"
#endif

#if !EVB_RTE_ACTIVE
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
		sys_error("ADC initialization failed\n");
	if (evb_can_init())
		sys_error("CAN initialization failed\n");
#if CONFIG_CANIF == 1
	if (evb_canif_init())
		sys_error("CanIf initialization failed\n");
#endif
	if (evb_i2c_init())
		sys_error("I2C initialization failed\n");
	evb_peripherals_init();
#if EVB_RTE_ACTIVE
	bcm_lamp_t lamp = {0};
#else
	unsigned previous = 0;
	show_buttons(previous);
#endif
	for (;;) {
		sys_update();
#if CONFIG_CANIF == 1
		uint32_t elapsed = evb_canif_rx_run();
#if CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
		if (elapsed) {
			uint32_t now_ms = time_get(0);
			const bool s2_pressed = (evb_buttons() & EVB_S2) != 0u;
			evb_load_requests_run(&lamp, now_ms, s2_pressed);
			evb_rte_io_run(now_ms, lamp.stable_pressed);
		}
#endif
		evb_canif_tx_run(elapsed);
#endif
#if CONFIG_FLASH_NVM == 1
		cvm_nvm_update();
#endif
		sys_feed();
#if !EVB_RTE_ACTIVE
		unsigned buttons = evb_buttons();
		if (buttons != previous) {
			show_buttons(buttons);
			previous = buttons;
		}
#endif
	}
}
