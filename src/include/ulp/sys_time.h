/**
 * @file sys_time.h
 * @brief System time and legacy deadlines. Include through ulp/sys.h.
 */

#ifndef __ULP_TIME_H__
#define __ULP_TIME_H__

#include <time.h>
#include <stdint.h>

void time_init(void);
void time_isr(void);

#if CONFIG_CPU_CVM0146 == 1
/**
 * @brief Read the current millisecond tick for timestamps and elapsed time.
 * @return Unsigned 32-bit tick. Zero is valid at startup and after wrap.
 */
uint32_t time_now_ms(void);
#endif

/** @brief Make a legacy deadline, reserving zero for an inactive timer.
 *  @param[in] ms Signed offset from the current tick, in milliseconds.
 *  @return Nonzero deadline for time_left(); not a raw timestamp.
 */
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

/**
 * @brief Busy wait without foreground dispatch. Nonpositive delays return immediately.
 * @param[in] ms Delay in milliseconds. Positive delays require a running tick.
 */
void mdelay(int16_t ms);
void udelay(int16_t us);

void time_on_halt_enter(void);
void time_on_halt_exit(void);

//used by external sync, such as RTC
void time_on_sync(int32_t ms_elapsed);
#endif
