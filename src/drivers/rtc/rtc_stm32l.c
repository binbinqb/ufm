/**
 *  \file rct_stm32l.c
 *  \brief
 *  2020-10-08 initial version by miaofng
 *
 */
#include "ulp/sys.h"
#include "ulp/rtc.h"

#include "stm32l4xx_ll_bus.h"
#include "stm32l4xx_ll_system.h"
#include "stm32l4xx_ll_pwr.h"
#include "stm32l4xx_ll_rcc.h"
#include "stm32l4xx_ll_utils.h"
#include "stm32l4xx_ll_cortex.h"
#include "stm32l4xx_ll_rtc.h"

#if CONFIG_WITH_LSE == 1
#define RTC_OSC_HZ CONFIG_LSE_VALUE
#else
#define RTC_OSC_HZ 32000
#endif

#define BCD2BIN(x) ((((x) >> 4) * 10) + ((x) & 0x0F))
uint32_t rtc_calendar_ss_get(void)
{
	unsigned ss = LL_RTC_TIME_GetSubSecond(RTC);
	unsigned hhmmss = LL_RTC_TIME_Get(RTC);
	unsigned wwddmmyy = LL_RTC_DATE_Get(RTC);
	unsigned s = BCD2BIN(__LL_RTC_GET_SECOND(hhmmss));
	unsigned m = BCD2BIN(__LL_RTC_GET_MINUTE(hhmmss));
	unsigned h = BCD2BIN(__LL_RTC_GET_HOUR(hhmmss));
	unsigned prediv_s = LL_RTC_GetSynchPrescaler(RTC);
	ss = (prediv_s - ss) * 1000 / (prediv_s + 1);
	ss += (h * 3600 + m * 60 + s) * 1000; //at most 1day, overflow!
	return ss;
}

uint32_t rtc_calendar_ss_elapsed(uint32_t t0)
{
	uint32_t t1 = rtc_calendar_ss_get();
	uint32_t delta_ms = (t1 >= t0) ? (t1 - t0) : (24*3600*1000 - t0 + t1);
	return delta_ms;
}

static void rtc_calendar_init(void)
{
	LL_RTC_InitTypeDef RTC_InitStruct = {0};
	LL_RTC_TimeTypeDef RTC_TimeStruct = {0};
	LL_RTC_DateTypeDef RTC_DateStruct = {0};

#if CONFIG_WITH_LSE == 1
	RTC_InitStruct.HourFormat = LL_RTC_HOURFORMAT_24HOUR;
	RTC_InitStruct.AsynchPrescaler = 31; //default = 32768hz
	RTC_InitStruct.SynchPrescaler = 1023; //32*1024=32768
	LL_RTC_Init(RTC, &RTC_InitStruct);
#else
	RTC_InitStruct.HourFormat = LL_RTC_HOURFORMAT_24HOUR;
	RTC_InitStruct.AsynchPrescaler = 31; //LSI = 32Khz
	RTC_InitStruct.SynchPrescaler = 999;
	LL_RTC_Init(RTC, &RTC_InitStruct);
#endif

	RTC_TimeStruct.Hours = 0x0;
	RTC_TimeStruct.Minutes = 0x0;
	RTC_TimeStruct.Seconds = 0x0;
	LL_RTC_TIME_Init(RTC, LL_RTC_FORMAT_BCD, &RTC_TimeStruct);

	RTC_DateStruct.WeekDay = LL_RTC_WEEKDAY_MONDAY;
	RTC_DateStruct.Month = LL_RTC_MONTH_JANUARY;
	RTC_DateStruct.Day = 0x1;
	RTC_DateStruct.Year = 0x0;
	LL_RTC_DATE_Init(RTC, LL_RTC_FORMAT_BCD, &RTC_DateStruct);
}

void rtc_init(void)
{
	LL_PWR_EnableBkUpAccess();
	LL_RCC_ForceBackupDomainReset();
	LL_RCC_ReleaseBackupDomainReset();

#if CONFIG_WITH_LSE == 1
	LL_RCC_LSE_SetDriveCapability(LL_RCC_LSEDRIVE_LOW);
	LL_RCC_LSE_Enable();

	/* Wait till LSE is ready */
	while(LL_RCC_LSE_IsReady() != 1) {
	}
	LL_RCC_SetRTCClockSource(LL_RCC_RTC_CLKSOURCE_LSE);
#else
	LL_RCC_LSI_Enable();

	/* Wait till LSE is ready */
	while(LL_RCC_LSI_IsReady() != 1) {
	}
	LL_RCC_SetRTCClockSource(LL_RCC_RTC_CLKSOURCE_LSI);
#endif

	LL_RCC_EnableRTC();
	rtc_calendar_init();

	LL_RTC_DisableWriteProtection(RTC);
	//LL_RTC_DeInit(RTC);
	LL_RTC_WAKEUP_Disable(RTC);
	while(!LL_RTC_IsActiveFlag_WUTW(RTC));
	LL_RTC_WAKEUP_SetClock(RTC, LL_RTC_WAKEUPCLOCK_DIV_16);
	LL_RTC_WAKEUP_SetAutoReload(RTC, RTC_OSC_HZ >> 4); //default 1s
	//LL_RTC_WAKEUP_Enable(RTC); //enable it when necessary
	LL_RTC_EnableIT_WUT(RTC);
	//LL_RTC_EnableWriteProtection(RTC);

	/*irq configuration, note:
	rtc wakeup is map to EXTI_LINE_20*/
	EXTI->IMR1  |= LL_EXTI_LINE_20;
	EXTI->RTSR1 |= LL_EXTI_LINE_20; //rising edge trig
	EXTI->FTSR1 &= ~LL_EXTI_LINE_20;
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_20);
	NVIC_ClearPendingIRQ(RTC_WKUP_IRQn);
	NVIC_EnableIRQ(RTC_WKUP_IRQn);
	//NVIC_SetPriority(RTC_WKUP_IRQn, (1UL << __NVIC_PRIO_BITS) - 2UL);
}

void RTC_WKUP_IRQHandler(void)
{
	/*EXTI must be clear before WUTF*/
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_20);
	LL_RTC_ClearFlag_WUT(RTC);
}

void rtc_wakeup_set(uint16_t tick)
{
	LL_RTC_WAKEUP_Disable(RTC);
	LL_RTC_ClearFlag_WUT(RTC);
	LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_20);
	NVIC_ClearPendingIRQ(RTC_WKUP_IRQn);
	while(!LL_RTC_IsActiveFlag_WUTW(RTC));
	if(tick != 0) {
		LL_RTC_WAKEUP_SetAutoReload(RTC, tick);
		LL_RTC_WAKEUP_Enable(RTC);
	}
}

uint16_t rtc_wakeup_get(void)
{
	return LL_RTC_WAKEUP_GetAutoReload(RTC);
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
	unsigned char CR = RTC->CR;
	CR &= 0x03;

	uint16_t ticks_per_second = RTC_OSC_HZ >> (4 - CR);
	int32_t ntick = LL_RTC_WAKEUP_GetAutoReload(RTC);
	int32_t ms = (ntick * 1000) / ticks_per_second;
	return ms;
}

uint16_t rtc_wakeup_set_ms(int32_t mS)
{
	/*CR1 Bits 2:0 WUCKSEL: Wakeup clock selection
	000: RTCCLK/16 is selected
	001: RTCCLK/08 is selected
	010: RTCCLK/04 is selected
	011: RTCCLK/02 is selected
	10x....
	*/
	unsigned char CR = RTC->CR;
	CR &= 0x03;

	uint16_t ticks_per_second = RTC_OSC_HZ >> (4 - CR);
	uint32_t ntick = (ticks_per_second * mS) / 1000;
	rtc_wakeup_set(ntick);
	return ticks_per_second;
}
