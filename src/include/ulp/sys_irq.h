#ifndef ULP_SYS_IRQ_H
#define ULP_SYS_IRQ_H

#include <stdint.h>
#include "ulp/config.h"
#include "ulp_cpu.h"

typedef uint32_t sys_irq_state_t;

/* 只在同一执行上下文按逆序恢复。CVM0146 沿用原来的四档分组，
 * 最高档中断仍可运行，不能从该档中断操作受保护的共享状态。 */
static inline sys_irq_state_t sys_irq_save(void)
{
	sys_irq_state_t state = __get_BASEPRI();
	if (state == 0 || state > 0x40u)
		__set_BASEPRI(0x40u);
	return state;
}

static inline void sys_irq_restore(sys_irq_state_t state)
{
	__set_BASEPRI(state);
}

#endif
