#ifndef ULP_SYS_IRQ_H
#define ULP_SYS_IRQ_H

#include <stdint.h>
#include "ulp/config.h"
#include "ulp_cpu.h"

typedef uint32_t sys_irq_state_t;

/*
 * CVM0146 使用 4 位优先级。PRIGROUP=0 时，数字越小，优先级越高。
 * BASEPRI 设为 0x40 后，以下是它对可配置中断的影响。
 *
 * CMSIS 优先级    寄存器编码      BASEPRI 的作用
 *    0 ~ 3       0x00 ~ 0x30    不屏蔽（含 CAN0 邮箱中断）
 *    4 ~ 15      0x40 ~ 0xF0    屏蔽（含 SysTick）
 *
 * 未被屏蔽的中断不能访问仅靠此处保护的共享状态。
 * 嵌套时保留更严格的屏蔽值，在同一上下文按相反顺序恢复。
 */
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
