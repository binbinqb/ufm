#ifndef __ULP_CPU_H__
#define __ULP_CPU_H__

#include "n32g032.h"

#ifdef __ICCARM__
//#include "cmsis_iccarm.h"
#endif

#ifdef __CC_ARM
//#include "cmsis_armcc.h"
#endif

#define DMA_CH(idx) (&DMA_CH1[idx])

#endif
