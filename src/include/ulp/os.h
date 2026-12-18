/**
 * @file
 * OS abstraction layer
 */

#ifndef __ULP_RTOS_H__
#define  __ULP_RTOS_H__

#include "ulp/config.h"
#if CONFIG_WITH_RTOS == 1
#include "os_arch.h"

#define os_sleep tos_sleep_ms
void __os_tick(void);
extern void thread_main(void *args);
#else
#define os_sleep(ms) sys_mdelay(ms)
#endif
#endif

