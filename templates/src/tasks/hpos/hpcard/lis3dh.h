/*
*	miaofng@2010 initial version
*/
#ifndef __LIS_3DH_H_
#define __LIS_3DH_H_

#include "ulp/sys.h"
#ifdef CONFIG_CPU_STM8L
#include "ulp/sys.h"
#else
#include <stdint.h>
#endif

typedef enum {
	LIS_SCALE_02G = 0,
	LIS_SCALE_04G,
	LIS_SCALE_08G,
	LIS_SCALE_16G,
} lis_scale_t;

typedef enum {
	LID_ODR_POWERDOWN,      //LP    NM    HR
	LIS_ODR_001HZ = 1,		//2     2     2uA
	LIS_ODR_010HZ,			//3     4     4
	LIS_ODR_025HZ,			//4     6     6
	LIS_ODR_050HZ,			//6     11    11
	LIS_ODR_100HZ,			//10    20    20
	LIS_ODR_200HZ,			//18    38    38
	LIS_ODR_400HZ,			//36    73    73
	LIS_ODR_1600HZ_LP,		//100   -     -
	LIS_ODR_1344HZ_NM,		//185   185   185
	LIS_ODR_5376HZ_LP = LIS_ODR_1344HZ_NM,
} lis_odr_t;

typedef struct {
	int16_t x; //unit: mG
	int16_t y;
	int16_t z;
} lis_data_t;

//spi & gpio init/deinit
void lis_bus_init(void);
void lis_bus_halt(void);

//nrf reg init, arc=0..15
void lis_init(lis_scale_t, lis_odr_t);
void lis_read(lis_data_t *pdata);

//do not use irq, to avoid mcu wake-up
int lis_has_motion(void);
int lis_has_freefall(void);

//isr callbacks
extern void lis_isr_on_freefall(void);

#endif /*__LIS_3DH_H_*/

