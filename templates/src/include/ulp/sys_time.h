/*pls do not call me directly
call sys.h instead*/

#ifndef __ULP_TIME_H__
#define __ULP_TIME_H__

#include <time.h>
#include <stdint.h>

void time_init(void);
void time_isr(void);

time_t time_get(int32_t ms);
int32_t time_left(time_t deadline);

#define time_expired(t) \
	(- time_left(t))

static inline time_t time_shift(time_t time, int ms)
{
	time_t result = time + ms;
	return result;
}

static inline int time_diff(time_t t0, time_t t1)
{
	int left = t0 - t1;
	return left;
}

void mdelay(int16_t ms);
void udelay(int16_t us);

void time_on_halt_enter(void);
void time_on_halt_exit(void);

//used by external sync, such as RTC
void time_on_sync(int32_t ms_elapsed);
#endif
