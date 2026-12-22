#ifndef ULP_SYS_MONITOR_H
#define ULP_SYS_MONITOR_H

#include <stdbool.h>
#include <stdint.h>

/* 每个记录只由一个前台上下文写，静态零初始化，复位后重新统计。
 * 时间为原始毫秒戳，零也是有效值。以次数和 active 判断是否发生及恢复。 */
typedef struct {
	uint32_t first_ms;      /* 第一次失败样本，零也是有效值 */
	uint32_t last_ms;       /* 最近一次失败样本 */
	uint32_t recovered_ms;  /* 最近一次恢复；再次失败不清零 */
	uint32_t occurrences;   /* 失败的进入次数，持续失败不重复计数 */
	bool active;            /* 当前是否仍失败；是否发生过看 occurrences */
} sys_fault_t;

static inline void sys_fault_sample(volatile sys_fault_t *fault, bool failed, uint32_t now_ms)
{
	if (!failed) {
		if (fault->active) {
			fault->recovered_ms = now_ms;
			fault->active = false;
		}
		return;
	}

	if (!fault->active) {
		if (fault->occurrences == 0)
			fault->first_ms = now_ms;
		if (fault->occurrences < UINT32_MAX)
			++fault->occurrences;
		fault->active = true;
	}
	fault->last_ms = now_ms;
}

typedef struct {
	uint32_t last_cycles;
	uint32_t max_cycles;
	uint32_t max_us;
} sys_duration_t;

/* 起止间隔须短于计数器一圈。仅在峰值变化时换算，微秒向上取整。 */
static inline void sys_duration_sample(volatile sys_duration_t *sample,
	uint32_t start, uint32_t end, uint32_t hz)
{
	if (hz == 0)
		return;
	uint32_t cycles = end - start;
	sample->last_cycles = cycles;
	if (cycles > sample->max_cycles) {
		sample->max_cycles = cycles;
		uint64_t us = ((uint64_t)cycles * 1000000u + hz - 1u) / hz;
		if (us > UINT32_MAX)
			us = UINT32_MAX;
		sample->max_us = (uint32_t)us;
	}
}

#endif
