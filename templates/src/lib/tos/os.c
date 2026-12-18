#include <intrinsics.h>
#include "ulp/sys.h"
#include "ulp/os.h"

#define TASK_STACK_SZ_DEF 512
#define TASK_PRIO_DEF 3

void __os_tick(void)
{
	if(tos_knl_is_running()) {
		tos_knl_irq_enter();
		tos_tick_handler();
		tos_knl_irq_leave();
	}
}

int __weak main(void)
{
	sys_init();
	__enable_interrupt();
	tos_knl_init();

	os_thread_new(
		"main",
		thread_main,
		NULL,
		TASK_STACK_SZ_DEF,
		TASK_PRIO_DEF
	);
	tos_knl_start();
}
