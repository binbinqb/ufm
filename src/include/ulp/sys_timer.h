#ifndef __SYS_TIMER_H__
#define __SYS_TIMER_H__

#include <stddef.h>

/* 前台或受屏蔽的 ISR 可注册，成功返回 0，空回调或池满返回 -1。
 * 回调在前台执行，正返回值为下次间隔。显式取消或重设优先于返回值。
 * 同一回调和参数只占一项，取消接口仅匹配空参数。 */
int sys_alarm_ex(int delay_ms, const void *callback, const void *callpara);
#define sys_alarm(ms, cb) sys_alarm_ex(ms, (const void *) cb, NULL)
void sys_alarm_cancel(const void *callback);

/* 启动时初始化一次。仅前台分发，嵌套更新跳过本轮定时器。
 * 取出回调后取消不撤回当前调用，回调中新登记的任务从下一轮开始。 */
void sys_timer_init(void);
void sys_timer_update(void);
int sys_timer_ms_left_min(void);

#endif
