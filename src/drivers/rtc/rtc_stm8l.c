/**
 *  \file led.c
 *  \brief
 *  2018-07-23 initial version by miaofng
 *  2020-01-28 add calendar support
 */
#include "ulp/sys.h"
#include "ulp/rtc.h"

/*stm8l052c6 do not have subsecond function ---- :(((((
so calendar s in fact is used with 1mS!!!
*/
#define CONFIG_RTC_TICK_TO_1MS 1

#define BCD2BIN(x) ((((x) >> 4) * 10) + ((x) & 0x0F))
uint32_t rtc_calendar_ss_get(void)
{
	RTC_WaitForSynchro();
#if CONFIG_RTC_TICK_TO_1MS == 1
	uint8_t s = RTC->TR1;
	uint8_t m = RTC->TR2;
	uint8_t h = RTC->TR3;
	(void)(RTC->DR3);
	s = BCD2BIN(s);
	m = BCD2BIN(m);
	h = (h & 0x0F) + ((h >> 4) & 0x03) * 10;
	uint32_t ss = h * 3600UL + m * 60UL + s; //at most 86.400S, overflow!
#else
	uint32_t ss = RTC_GetSubSecond();
#endif
	return ss;
}

uint32_t rtc_calendar_ss_elapsed(uint32_t t0)
{
	uint32_t t1 = rtc_calendar_ss_get();
#if CONFIG_RTC_TICK_TO_1MS == 1
	uint32_t delta_ms = (t1 >= t0) ? (t1 - t0) : (24*60*60UL - t0 + t1);
#else
	uint32_t delta_ms = (t1 >= t0) ? (t1 - t0) : (65536UL - t0 + t1);
#endif
	return delta_ms;
}

static void rtc_calendar_init(void)
{
	RTC_InitTypeDef RTC_InitStr;
	RTC_InitStr.RTC_HourFormat = RTC_HourFormat_24;
#if CONFIG_RTC_TICK_TO_1MS == 1
	#if CONFIG_WITH_LSE == 1
		#error "???"
	#else
		#define RTC_OSC_HZ 38000
		RTC_InitStr.RTC_AsynchPrediv = 38 - 1; //38 * 1000 * 1Hz = 38000Hz
		RTC_InitStr.RTC_SynchPrediv =  0;
	#endif
#else
	#if CONFIG_WITH_LSE == 1
		#define RTC_OSC_HZ CONFIG_LSE_VALUE
		RTC_InitStr.RTC_AsynchPrediv = 32 - 1; //32 * 1024 * 1Hz = 32768Hz
		RTC_InitStr.RTC_SynchPrediv = 1024 - 1;
	#else
		#define RTC_OSC_HZ 38000
		RTC_InitStr.RTC_AsynchPrediv = 38 - 1; //38 * 1000 * 1Hz = 38000Hz
		RTC_InitStr.RTC_SynchPrediv =  1000 - 1;
	#endif
#endif
	RTC_Init(&RTC_InitStr);

#if 0
	RTC_TimeTypeDef   RTC_TimeStr;
	RTC_TimeStr.RTC_H12     = RTC_H12_AM;
	RTC_TimeStr.RTC_Hours   = 00;
	RTC_TimeStr.RTC_Minutes = 00;
	RTC_TimeStr.RTC_Seconds = 00;
	RTC_SetTime(RTC_Format_BIN, &RTC_TimeStr);
#endif
}

void rtc_init(void)
{
	RTC_DeInit();
	CLK_PeripheralClockConfig(CLK_Peripheral_RTC, ENABLE);
	rtc_calendar_init();

	RTC_WakeUpCmd(DISABLE);
	RTC_WakeUpClockConfig(RTC_WakeUpClock_RTCCLK_Div2);
	RTC_SetWakeUpCounter(RTC_OSC_HZ >> 1); //default 1s

	RTC_ITConfig(RTC_IT_WUT, ENABLE);
	ITC_SetSoftwarePriority(RTC_IRQn, ITC_PriorityLevel_3);
}

INTERRUPT_HANDLER(RTC_CSSLSE_IRQHandler, 4)
{
	//RTC_ClearITPendingBit(RTC_IT_WUT);
	RTC->ISR2 = ~(1 << 2); //bit2 = WUTF
}

void rtc_wakeup_set(uint16_t tick)
{
	RTC_WakeUpCmd(DISABLE);
	if(tick != 0) {
		RTC_SetWakeUpCounter(tick);
		RTC_WakeUpCmd(ENABLE);
	}
}

uint16_t rtc_wakeup_get(void)
{
	return RTC_GetWakeUpCounter();
}

int32_t rtc_wakeup_get_ms(void)
{
	/*CR1 Bits 2:0 WUCKSEL: Wakeup clock selection
	000: RTCCLK/16 is selected
	001: RTCCLK/08 is selected
	010: RTCCLK/04 is selected
	011: RTCCLK/02 is selected
	10x....
	*/
	unsigned char CR1 = RTC->CR1;
	CR1 &= 0x03;

	uint16_t ticks_per_second = RTC_OSC_HZ >> (4 - CR1);
	int32_t ntick = RTC_GetWakeUpCounter();
	int32_t ms = (ntick * 1000) / ticks_per_second;
	return ms;
}

uint16_t rtc_wakeup_set_ms(int32_t ms)
{
	uint16_t ticks_per_second = RTC_OSC_HZ >> 1;
	if(ms <= 0) RTC_WakeUpCmd(DISABLE);
	else {
		int32_t ntick = (ticks_per_second * ms) / 1000;
		for(int8_t i = RTC_WakeUpClock_RTCCLK_Div2; i >= RTC_WakeUpClock_RTCCLK_Div16; i --) {
			if(ntick <= 65535) {
				RTC_WakeUpCmd(DISABLE);
				RTC_WakeUpClockConfig((RTC_WakeUpClock_TypeDef) i);
				RTC_SetWakeUpCounter((uint16_t)ntick);
				RTC_WakeUpCmd(ENABLE);
				break;
			}
			ticks_per_second >>= 1;
			ntick >>= 1;
		}

		sys_assert(ntick <= 65535);
	}
	return ticks_per_second;
}
