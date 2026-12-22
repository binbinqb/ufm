#ifndef PROFILE_CVM0146_H
#define PROFILE_CVM0146_H

#include "ulp/sys.h"

/* 仅在产品启动时调用。保留调试器现有计数，不清 CYCCNT。
 * 未实现、未能启动或频率未知时返回 0，不能把不可用误记为零耗时。 */
static inline uint32_t cvm_profile_init(void)
{
	uint32_t hz = 0;
	if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_CORE, &hz) || hz == 0)
		return 0;
	uint32_t demcr = CoreDebug->DEMCR;
	CoreDebug->DEMCR = demcr | CoreDebug_DEMCR_TRCENA_Msk;
	__DSB();
	__ISB();
	uint32_t ctrl = DWT->CTRL;
	if (!(ctrl & DWT_CTRL_NOCYCCNT_Msk)) {
		DWT->CTRL = ctrl | DWT_CTRL_CYCCNTENA_Msk;
		uint32_t before = DWT->CYCCNT;
		__NOP();
		__NOP();
		if (DWT->CYCCNT != before)
			return hz;
		DWT->CTRL = ctrl;
	}
	CoreDebug->DEMCR = demcr;
	return 0;
}

static inline uint32_t cvm_profile_cycles(void)
{
	return DWT->CYCCNT;
}

static inline uint32_t cvm_profile_stack(void)
{
	return __get_MSP();
}

#endif
