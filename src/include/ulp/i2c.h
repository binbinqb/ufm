/*
*	miaofng@2019 initial version
*/
#ifndef __I2C_H_
#define __I2C_H_

#include "sys.h"

typedef struct {
	int (*init)(uint32_t bps);
	int (*poll)(uint8_t chip); // return non-zero in case chip is busy
	int (*wbuf)(uint8_t chip, uint32_t addr, uint8_t alen, const void *data, int len);
	int (*rbuf)(uint8_t chip, uint32_t addr, uint8_t alen, void *data, int len);
	void (*stop)(void);
} i2c_bus_t;

extern const i2c_bus_t i2c1;
extern const i2c_bus_t i2c2;
extern const i2c_bus_t i2cs;
#if CONFIG_CPU_CVM0146 == 1
extern const i2c_bus_t i2c0;
#endif

#endif /*__I2C_H_*/
