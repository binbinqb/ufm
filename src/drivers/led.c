/**
 *  \file led.c
 *  \brief
 *  2018-07-23 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/led.h"
#include "ulp/gpio.h"

__weak void led_hwInit(void){};
__weak void led_hwSetStatus(led_t led, led_status_t status)
{
#if CONFIG_DRIVER_GPIO == 1
	extern gpio_t gpio_LED_G;
	extern gpio_t gpio_LED_R;

	switch(led) {
	case LED_SYS:
		gpio_set_fast(LED_G, status ? 1 : 0);
		break;
	case LED_ERR:
		gpio_set_fast(LED_R, status ? 1 : 0);
		break;
	case LED_EXT_R:
		gpio_set("LED_EXT_R", status ? 1 : 0);
		break;
	case LED_EXT_G:
		gpio_set("LED_EXT_G", status ? 1 : 0);
		break;
	default:
		break;
	}
#endif
}

__weak void led_color(int32_t rgb)
{
}

static int flag_status; //status to expect
static int flag_flash;
static int flag_hwstatus; //current status
static int flag_combine[LED_COMBINE_NR_MAX];

#if CONFIG_SYS_TIMER == 1
#else
static time_t led_timer;
#endif

static void led_Update_Immediate(void)
{
	/*calcu the new status of leds*/
	int update = flag_status ^ flag_hwstatus;
	flag_hwstatus = flag_status;
	for(int led = 0; led < NR_OF_LED; led ++) {
		if(update == 0)
			break;

		if(update & (1 << led)) {
			led_status_t led_status = LED_OFF;
			if(flag_status & (1 << led)) led_status = LED_ON;
			led_hwSetStatus((led_t)led, led_status);
		}
	}
}

int led_update(void)
{
#if CONFIG_SYS_TIMER == 1
#else
	if(time_left(led_timer) > 0)
		return 0;
	led_timer = time_get(LED_FLASH_MS);
#endif
	flag_status ^= flag_flash;
	led_Update_Immediate();
	return LED_FLASH_MS;
}

void led_init(void)
{
	flag_status = flag_hwstatus = 0;
	flag_flash = 0;
#if CONFIG_SYS_TIMER == 1
	sys_alarm(LED_FLASH_MS, led_update);
#else
	led_timer = time_get(LED_FLASH_MS);
#endif
	led_hwInit();
}

/*combine() method is used to auto turn off
other led, such as: led_on(LED_R) will auto
turn off LED_G and clear flash(LED_G)*/
int led_combine_set(int idx, int mask)
{
	int ecode = -1;
	sys_verify((idx >= 0) && (idx < LED_COMBINE_NR_MAX));
	flag_combine[idx] = mask;
	ecode = 0;
error:
	return ecode;
}

static void led_combine_process(led_t led)
{
	for(int i = 0; i < LED_COMBINE_NR_MAX; i ++) {
		int combine = flag_combine[i];
		if(combine & (1 << (int)led)) {
			for(int ledx = 0; ledx < NR_OF_LED; ledx ++) {
				int mask = 1 << ledx;
				if(combine & mask) {
					if(ledx != led) {
						/*clear turn on & flash effect*/
						flag_status &= ~ mask;
						flag_flash  &= ~ mask;
					}
				}
			}

			/*clear ecode effect*/
			#if CONFIG_LED_ECODE == 1
			if(combine & (1 << LED_ERR)) { //LED_ERR is in combine
				led_error(0);
			}
			#endif
		}
	}
}

void led_on(led_t led)
{
	led_combine_process(led);
	int mask = 1 << led;
	flag_status |= mask;
	flag_flash  &= ~ mask;
	led_Update_Immediate();
}

void led_off(led_t led)
{
	led_combine_process(led);
	int mask = 1 << led;
	flag_status &= ~ mask;
	flag_flash &= ~ mask;
	led_Update_Immediate();
}

void led_inv(led_t led)
{
	led_combine_process(led);
	int mask = 1 << led;
	flag_status ^= mask;
	flag_flash &= ~ mask;
	led_Update_Immediate();
}

void led_flash(led_t led)
{
	led_combine_process(led);
	int mask = 1 << led;
	if(!(flag_flash & mask)) {
		flag_flash |= mask;
		flag_status &= ~ mask;
	}
}
