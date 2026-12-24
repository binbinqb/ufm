#ifndef UFM_UDS_ELAPSED_H
#define UFM_UDS_ELAPSED_H

#include "../stack/uds.h"

/* 对齐供应商 Stimer_Tick。零周期和已到界但未置位的计时器保持原状。 */
static inline void uds_timer_advance(StimerType *timer, uint32_t elapsed_ms)
{
	if (!timer->enable || timer->overflow || timer->counter >= timer->period)
		return;

	uint32_t left = timer->period - timer->counter;
	if (elapsed_ms >= left) {
		timer->counter = timer->period;
		timer->overflow = true;
	} else {
		timer->counter += elapsed_ms;
	}
}

/* 仅用于前台连续补时，中间不能穿插收帧、回调或 Uds_Run。 */
static inline void uds_advance_ms(UdsType *server, uint32_t elapsed_ms)
{
	if (!server || !server->active)
		return;
	server->timeStamp_ms += elapsed_ms;
	uds_timer_advance(&server->p2ServerTimer, elapsed_ms);
	uds_timer_advance(&server->p2xServerTimer, elapsed_ms);
	uds_timer_advance(&server->s3ServerTimer, elapsed_ms);
}

#endif
