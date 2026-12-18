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
#include "intrinsics.h"

#if CONFIG_CPU_CM32M10X == 1
#include "cm32m101a.h"
#include "cm32m101a_rcc.h"
#endif

static volatile uint32_t jiffies;

void time_init(void)
{
	uint32_t sys_hz = 0;
#if CONFIG_CPU_CM32M10X == 1
	{
		RCC_ClocksType clks;
		RCC_GetClocksFreqValue(&clks);
		sys_hz = clks.SysclkFreq;
	}
#endif
#if CONFIG_CPU_CVM0146 == 1
	if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_CORE, &sys_hz) || sys_hz < 1000)
		while (1) {}
#endif
	jiffies = 0;
	if (SysTick_Config(sys_hz / 1000))
		while (1) {}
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
#if 1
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
#if CONFIG_CPU_CVM0146 == 1
	if (us <= 0)
		return;
	uint32_t period = SysTick->LOAD + 1;
	uint32_t remaining = (period / 1000) * us;
	uint32_t prev = SysTick->VAL;
	while (remaining) {
		uint32_t now = SysTick->VAL;
		uint32_t elapsed = prev >= now ? prev - now : prev + period - now;
		if (elapsed >= remaining)
			break;
		remaining -= elapsed;
		prev = now;
	}
#else
	us -= 5;
	int nloops = us * (80 / 5);
	while(nloops -- > 0);
#endif
}
