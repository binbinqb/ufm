#ifndef __ULP_CPU_H__
#define __ULP_CPU_H__

#include "cm32m101a.h"

#ifdef __ICCARM__
#include "cmsis_iccarm.h"
#endif

#ifdef __CC_ARM
#include "cmsis_armcc.h"
#endif

#define DMA_CH(idx) (&DMA_CH1[idx])

#endif
