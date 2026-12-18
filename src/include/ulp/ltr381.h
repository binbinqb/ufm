/*
 *	miaofng@2020 initial version
 */

#ifndef __LTR381_H__
#define __LTR381_H__

#include "i2c.h"
#include <stdint.h>

typedef enum {
	LTR381_G_X01 = 0x00,
	LTR381_G_X03 = 0x01,
	LTR381_G_X06 = 0x02,
	LTR381_G_X09 = 0x03,
	LTR381_G_X18 = 0x04
} ltr381_gain_t;

typedef enum {
	LTR381_20BIT_400MS,
	LTR381_19BIT_200MS,
	LTR381_18BIT_100MS,
	LTR381_17BIT_50MS,
	LTR381_16BIT_25MS,
} ltr381_bits_t;

typedef enum {
	LTR381_RATE_25MS,
	LTR381_RATE_50MS,
	LTR381_RATE_100MS,
	LTR381_RATE_200MS,
	LTR381_RATE_500MS,
	LTR381_RATE_1000MS,
	LTR381_RATE_2000MS,
} ltr381_rate_t;

typedef struct {
	unsigned ir;
	unsigned r;
	unsigned g;
	unsigned b;
} ltr381_raw_t;

#define LTR381_GAIN_DEF LTR381_G_X03

int ltr381_init(i2c_bus_t *i2c); //return 0 in case ok
int ltr381_config_gain(ltr381_gain_t g);
int ltr381_config_rate(ltr381_rate_t rate, ltr381_bits_t bits);

int ltr381_poll(void); //new data is ready or not
int ltr381_read_lux(float *plux);
int ltr381_read_raw(ltr381_raw_t *raw);

#endif /* __LTR381_H__ */
