#include <assert.h>
#include "ulp/sys_monitor.h"

int main(void)
{
	volatile sys_fault_t fault = {0};
	sys_fault_sample(&fault, false, 0);
	assert(!fault.active && fault.occurrences == 0);

	/* 时间戳 0 是有效值，是否发生只能看 active/occurrences。 */
	sys_fault_sample(&fault, true, 0);
	assert(fault.active && fault.occurrences == 1);
	assert(fault.first_ms == 0 && fault.last_ms == 0 && fault.recovered_ms == 0);
	sys_fault_sample(&fault, true, 7);
	assert(fault.occurrences == 1 && fault.first_ms == 0 && fault.last_ms == 7);
	sys_fault_sample(&fault, false, 10);
	assert(!fault.active && fault.recovered_ms == 10 && fault.last_ms == 7);
	sys_fault_sample(&fault, false, 12);
	assert(fault.recovered_ms == 10);

	/* 再次发生累计次数，首次时间不覆盖；recovered_ms 保留最近一次恢复。 */
	sys_fault_sample(&fault, true, 20);
	assert(fault.active && fault.occurrences == 2 && fault.first_ms == 0);
	assert(fault.last_ms == 20 && fault.recovered_ms == 10);
	sys_fault_sample(&fault, false, 30);
	assert(!fault.active && fault.recovered_ms == 30);

	fault.occurrences = UINT32_MAX;
	fault.active = false;
	sys_fault_sample(&fault, true, 40);
	assert(fault.active && fault.occurrences == UINT32_MAX && fault.last_ms == 40);

	volatile sys_duration_t duration = {0};
	sys_duration_sample(&duration, 100, 101, 120000000);
	assert(duration.last_cycles == 1 && duration.max_cycles == 1 && duration.max_us == 1);
	sys_duration_sample(&duration, 100, 100, 120000000);
	assert(duration.last_cycles == 0 && duration.max_cycles == 1 && duration.max_us == 1);
	sys_duration_sample(&duration, 0, 120, 120000000);
	assert(duration.max_cycles == 120 && duration.max_us == 1);
	sys_duration_sample(&duration, 0, 121, 120000000);
	assert(duration.max_cycles == 121 && duration.max_us == 2);

	/* 计数器回绕按无符号差；未知频率不清除已测到的值。 */
	sys_duration_sample(&duration, UINT32_MAX, 7, 120000000);
	assert(duration.last_cycles == 8 && duration.max_cycles == 121);
	sys_duration_sample(&duration, 0, 121, 0);
	assert(duration.last_cycles == 8 && duration.max_cycles == 121);

	/* 极端换算结果饱和，不能因乘法溢出变成很小的微秒数。 */
	sys_duration_sample(&duration, 0, UINT32_MAX, 1);
	assert(duration.max_cycles == UINT32_MAX && duration.max_us == UINT32_MAX);
	return 0;
}
