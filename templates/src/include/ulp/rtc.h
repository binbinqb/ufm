/*
 * Author    : dusk
 * miaofng@2010, api update to new format
 */

#ifndef __RTC_H_
#define __RTC_H_

#include "config.h"

void rtc_init(void);

//wakeup timer
uint16_t rtc_wakeup_set_ms(int32_t ms); //return ticks_per_second
int32_t rtc_wakeup_get_ms(void); //return wakeup period, unit: mS
void rtc_wakeup_set(uint16_t tick);
uint16_t rtc_wakeup_get(void);

//calendar subsecond api
uint32_t rtc_calendar_ss_get(void);
uint32_t rtc_calendar_ss_elapsed(uint32_t t0);

#endif /* __RTC_H_ */
