/**
 *  \file led.c
 *  \brief
 *  2018-07-23 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/rtc.h"

static time_t jiffies = 0;

/*TIM4 = systick, 1mS*/
void time_init(void)
{
	/* TIM4 configuration:
	- TIM4CLK is set to 16 MHz, the TIM4 Prescaler is equal to 128 so the TIM1 counter
	clock used is 16 MHz / 128 = 125 000 Hz
	- With 125 000 Hz we can generate time base:
	  max time base is 2.048 ms if TIM4_PERIOD = 255 --> (255 + 1) / 125000 = 2.048 ms
	  min time base is 0.016 ms if TIM4_PERIOD = 1   --> (  1 + 1) / 125000 = 0.016 ms
	- In this example we need to generate a time base equal to 1 ms
	so TIM4_PERIOD = (0.001 * 125000 - 1) = 124 */

	CLK_PeripheralClockConfig(CLK_Peripheral_TIM4, ENABLE);

	#define TIM4_PERIOD 124
	TIM4_TimeBaseInit(TIM4_Prescaler_128, TIM4_PERIOD);
	TIM4_ClearFlag(TIM4_FLAG_Update);
	TIM4_ITConfig(TIM4_IT_Update, ENABLE);
	ITC_SetSoftwarePriority(TIM4_UPD_OVF_TRG_IRQn, ITC_PriorityLevel_2);
	TIM4_Cmd(ENABLE);
}

void time_on_halt_enter(void)
{
	//TIM4_Cmd(DISABLE);
	//CLK_PeripheralClockConfig(CLK_Peripheral_TIM4, DISABLE);
}

void time_on_halt_exit(void)
{
	//CLK_PeripheralClockConfig(CLK_Peripheral_TIM4, ENABLE);
	//TIM4_Cmd(ENABLE);
}

void time_isr(void)
{
	jiffies ++;
}

void time_on_sync(int32_t ms_elapsed)
{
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

/*@core=16MHz, measure by scope,
udelay(480)->486uS*/
void udelay(int16_t us)
{
	while(us -- > 0) {
		asm("nop");
		asm("nop");
		asm("nop");
		asm("nop");
		asm("nop");
		asm("nop");
		asm("nop");
		asm("nop");
		asm("nop");
		asm("nop");
	}
}
