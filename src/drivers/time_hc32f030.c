/**
 *  \file time_stm32l.c
 *  \brief
 *  2020-10-08 initial version by miaofng
 *  warning:
 *  - do not enable other irq except RTC when halt
 *  todo:
 *  - use LPtimer could solve that limitation
 */

#include "ulp/sys.h"
#include "ulp/rtc.h"

#if CONFIG_CPU_HC32F460 == 1
#include "system_hc32f460.h"
#include "hc32f460.h"
#else
#include "sysctrl.h"
#endif

static time_t jiffies = 0;

void time_init(void)
{
	jiffies = 0;
	SysTick_Config(SystemCoreClock / 1000);

#if CONFIG_DRIVER_RTC == 1
	rtc_init();
#endif
}

void time_on_halt_enter(void)
{
}

void time_on_halt_exit(void)
{
}

void time_isr(void)
{
	jiffies ++;
}

void time_on_sync(int32_t ms_elapsed)
{
	/*
	jiffies         count the mS when cpu is alive
	jiffies_sync    count the mS when cpu in halt State

	- if not waked up by RTC, mcu must halt asap, such as
	just set a flag then go to halt again
	- when waked up from STOP2 mode, HSE and PLL must
	re-init or SPI/UART/... can not be used
	*/

	//jiffies = 0;
	jiffies += ms_elapsed;
}

time_t time_get(int32_t ms)
{
	//do not exceed 10s, or dangerous
	//sys_assert(ms < 30000);
	time_t time = (time_t)(jiffies + ms);

	//to help caller timer running check
	time += (time == 0) ? 1 : 0;
	return time;
}

int32_t time_left(time_t deadline)
{
	int32_t ms = deadline - jiffies;
	//do not exceed 10s, or dangerous
	//sys_assert(ms < 30000 || ms > -30000);
	return ms;
}

void mdelay(int16_t ms)
{
#if 0
	time_t deadline = time_get(ms);
	while(time_left(deadline) > 0);
#else
	while(ms -- > 0) {
		udelay(1000);
	}
#endif
}

/* sys core clock = 80MHz, each loop takes up 5 cycles
so nloops = us / ((1/80mhz)*5) = us * 80 / 5
*/
void udelay(int16_t us)
{
	us -= 5;
	int nloops = us * (80 / 5);
	while(nloops -- > 0);
}
