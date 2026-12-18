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
//#include "stm32l4xx_ll_system.h"
#include "stm32f1xx_ll_cortex.h"

static time_t jiffies = 0;
static time_t jiffies_sync = 0;

void time_init(void)
{
	jiffies = 0;

	//LL_Init1msTick(80000000);
	SysTick->LOAD  = (uint32_t)(HAL_RCC_GetHCLKFreq()/1000 - 1UL);
	SysTick->VAL   = 0UL;
	SysTick->CTRL  = \
		SysTick_CTRL_CLKSOURCE_Msk |
		SysTick_CTRL_TICKINT_Msk   |
		SysTick_CTRL_ENABLE_Msk;

	LL_SYSTICK_SetClkSource(LL_SYSTICK_CLKSOURCE_HCLK);

	//set Priority for Systick Interrupt
	NVIC_SetPriority (SysTick_IRQn, (1UL << __NVIC_PRIO_BITS) - 1UL);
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
	jiffies_sync += ms_elapsed;
}

time_t time_get(int32_t ms)
{
	//do not exceed 10s, or dangerous
	//sys_assert(ms < 30000);
	time_t time = (time_t)(jiffies_sync + jiffies + ms);

	//to help caller timer running check
	time += (time == 0) ? 1 : 0;
	return time;
}

int32_t time_left(time_t deadline)
{
	int32_t ms = deadline - jiffies - jiffies_sync;
	//do not exceed 10s, or dangerous
	//sys_assert(ms < 30000 || ms > -30000);
	return ms;
}

void mdelay(int16_t ms)
{
	time_t deadline = time_get(ms);
	while(time_left(deadline) > 0);
}

/* verified with scope in stm32f103 nucleo board
when sys core clock = 64MHz
*/
void udelay(int16_t us)
{
	int nloops = us * 9;
	while(nloops -- > 0);
}

uint32_t HAL_GetTick(void)
{
  return (uint32_t) jiffies;
}
