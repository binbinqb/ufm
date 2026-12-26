/**
 *  \file sys.c
 *  \brief
 *  2021-06-17 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/led.h"
#include "ulp/console.h"
#include "ulp/sys_timer.h"
#include "shell/shell.h"

int sys_ecode = 0;
const char *sys_emsg = "OK";
static uint8_t sys_low_power_mode = 0;

__weak void __sys_init(void) {}
__weak void __sys_tick(void) {}
__weak void __sys_ready(void) {}
__weak void __sys_update(void) {}

__weak const sys_emsg_t sys_emsg_list[] = {
	{0, "OK"},
};

int sys_low_power(int low_power_mode)
{
	sys_low_power_mode = low_power_mode;
	return 0;
}

void sys_update(void)
{
	if(sys_low_power_mode == 0) { //traditional mode
		__sys_update();

		#if CONFIG_LED_SYS_ECODE == 1
		if(sys_ecode) led_on(LED_ERR);
		else led_off(LED_ERR);
		#endif

		#if CONFIG_CONSOLE_BRIDGE == 1
		console_update();
		#endif

		#if CONFIG_LIB_SHELL == 1
		shell_Update();
		#endif
	}

#if CONFIG_SYS_TIMER == 1
	sys_timer_update();
#else
	if (sys_low_power_mode)
		__sys_update();
	led_update();
#endif

#if CONFIG_SYS_TIMER == 1
	if(sys_low_power_mode) {
		int ms_to_wakeup = sys_timer_ms_left_min();
		if(ms_to_wakeup > 0) {
			sys_halt(ms_to_wakeup);
		}
		else {
			//don't sleep! get up and work first ...
		}
	}
#endif
}

__weak void sys_mdelay(int ms)
{
	if (ms <= 0) {
		return;
	}

	time_t deadline = time_get(ms);
	while (time_left(deadline) > 0) {
		sys_update();
	}
}

__weak const char *sys_translate(int ecode)
{
	const char *emsg = "UNDEF";
	for(int i = 0;; i ++) {
		if(ecode == sys_emsg_list[i].ecode) {
			emsg = sys_emsg_list[i].emsg;
			break;
		}
		if(sys_emsg_list[i].ecode == 0) {
			//list is finished
			break;
		}
	}

	return emsg;
}
