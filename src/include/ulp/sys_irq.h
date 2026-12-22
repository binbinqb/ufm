#ifndef ULP_SYS_IRQ_H
#define ULP_SYS_IRQ_H

#include <stdint.h>
#include "ulp/config.h"
#include "ulp_cpu.h"

#if CONFIG_CPU_CH579 == 1
#include "CH57x_common.h"
#endif
#if CONFIG_CORE_STM8 == 1
#include <intrinsics.h>
typedef __istate_t sys_irq_state_t;
#else
typedef uint32_t sys_irq_state_t;
#endif

/* 只在同一执行上下文按逆序恢复。CM3/4 沿用原来的四档分组，
 * 最高档中断仍可运行，不能从该档中断操作受保护的共享状态。 */
static inline sys_irq_state_t sys_irq_save(void)
{
#if CONFIG_CORE_STM8 == 1
	sys_irq_state_t state = __get_interrupt_state();
	__disable_interrupt();
#elif CONFIG_CORE_CM0 == 1
	sys_irq_state_t state = __get_PRIMASK();
	__disable_irq();
#else
	sys_irq_state_t state = __get_BASEPRI();
	if (state == 0 || state > 0x40u)
		__set_BASEPRI(0x40u);
#endif
	return state;
}

static inline void sys_irq_restore(sys_irq_state_t state)
{
#if CONFIG_CORE_STM8 == 1
	__set_interrupt_state(state);
#elif CONFIG_CORE_CM0 == 1
	__set_PRIMASK(state);
#else
	__set_BASEPRI(state);
#endif
}

#endif
