#include <assert.h>
#include "ulp/sys.h"
#include "ulp/sys_timer.h"

uint32_t mask;
static unsigned now = 100;
static int hooks, leds, sleeps, calls, other;

static unsigned deadline_reads;

time_t time_get(int32_t ms)
{
	++deadline_reads;
	return now + ms;
}
int32_t time_left(time_t deadline) { return (int32_t)((uint32_t)deadline - now); }
static int advance_tick;

void __sys_update(void)
{
	++hooks;
	if (advance_tick) {
		++now;
	}
}
void led_update(void) { ++leds; }
void sys_halt(int32_t ms) { assert(ms > 0); ++sleeps; }

static int victim(void)
{
	++other;
	return 0;
}

static int repeat(void)
{
	assert(mask == 0);
	++calls;
	assert(calls <= 2);
	sys_timer_update();
	if (calls == 1) {
		sys_alarm_cancel(victim);
		assert(sys_alarm(0, repeat) == 0);
		return 500;
	}
	sys_alarm_cancel(repeat);
	return 5;
}

static int count_arg(const void *arg)
{
	assert(arg);
	++other;
	return 0;
}

static int replace_next(void)
{
	/* 池满时取消后继，下一次申请只能复用该槽。 */
	sys_alarm_cancel(victim);
	assert(sys_alarm(0, victim) == 0);
	return 0;
}

static int periodic(void)
{
	++calls;
	return 5;
}

static void check_mask(unsigned initial, unsigned expected)
{
	mask = initial;
	sys_irq_state_t outer = sys_irq_save();
	assert(mask == expected);
	sys_irq_state_t inner = sys_irq_save();
	assert(mask == expected);
	sys_irq_restore(inner);
	assert(mask == expected);
	sys_irq_restore(outer);
	assert(mask == initial);
}

int main(void)
{
	sys_mdelay(0);
	sys_mdelay(-1);
	assert(deadline_reads == 0);
	assert(hooks == 0);
	check_mask(64, 64);
	check_mask(0, 64);
	check_mask(32, 32);
	check_mask(128, 64);
	mask = 0;
	sys_timer_init();
	assert(sys_timer_ms_left_min() == 3600000);
	now = UINT32_MAX - 15U;
	assert(sys_alarm(40, victim) == 0);
	assert(sys_alarm(10, periodic) == 0);
	assert(sys_timer_ms_left_min() == 10);
	sys_timer_update();
	assert(sys_alarm(5, victim) == 0);
	assert(sys_timer_ms_left_min() == 5);
	now += 6;
	assert(sys_timer_ms_left_min() == -1);
	sys_alarm_cancel(victim);
	assert(sys_timer_ms_left_min() == 4);
	now = 100;
	assert(mask == 0);
	sys_timer_init();
	assert(sys_alarm(0, victim) == 0);
	sys_update();
	assert(hooks == 1 && leds == 1 - CONFIG_SYS_TIMER);
	assert(other == CONFIG_SYS_TIMER);
	assert(sys_low_power(1) == 0);
	sys_update();
	assert(hooks == 2 - CONFIG_SYS_TIMER && sleeps == CONFIG_SYS_TIMER);
	assert(leds == 2 * (1 - CONFIG_SYS_TIMER));

	sys_timer_init();
	other = 0;
	assert(sys_alarm(0, repeat) == 0);
	assert(sys_alarm(1, victim) == 0);
	++now;
	sys_timer_update();
	assert(calls == 1 && other == 0);
	sys_timer_update();
	assert(calls == 2 && other == 0);
	now += 500;
	sys_timer_update();
	assert(calls == 2);
	assert(sys_alarm(0, periodic) == 0);
	sys_timer_update();
	now += 4;
	sys_timer_update();
	assert(calls == 3);
	++now;
	sys_timer_update();
	assert(calls == 4);
	sys_alarm_cancel(periodic);

	int args[32];
	assert(sys_alarm_ex(0, NULL, NULL) == -1);
	for (unsigned i = 0; i < 32; ++i)
		assert(sys_alarm_ex(0, count_arg, &args[i]) == 0);
	assert(sys_alarm(0, victim) == -1);
	assert(mask == 0);
	sys_timer_update();
	assert(other == 32);
	assert(sys_alarm(0, victim) == 0);
	sys_timer_update();
	assert(other == 33);

	assert(sys_alarm(0, replace_next) == 0);
	assert(sys_alarm(1, victim) == 0);
	for (unsigned i = 0; i < 30; ++i)
		assert(sys_alarm_ex(10, count_arg, &args[i]) == 0);
	++now;
	sys_timer_update();
	assert(other == 33);
	sys_timer_update();
	assert(other == 34);
	now += 10;
	sys_timer_update();
	assert(other == 64);

	sys_timer_init();
	sys_low_power(0);
	hooks = 0;
	advance_tick = 1;
	now = UINT32_MAX - 1U;
	sys_mdelay(3);
	assert(now == 1 && hooks == 3);
	return 0;
}
