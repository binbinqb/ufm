/*
*	miaofng@2019-01-23 initial version
*/
#ifndef __LISXDH_H_
#define __LISXDH_H_

#include "config.h"
#include "spi.h"

//ODR
enum {
	ODR_PWR_DOWN = 0x00,
	ODR_HZ_0001 = 0x01, //2uA@LP
	ODR_HZ_0010 = 0x02, //3uA@LP
	ODR_HZ_0025 = 0x03, //4uA@LP
	ODR_HZ_0050 = 0x04, //6uA@LP
	ODR_HZ_0100 = 0x05, //10uA@LP
	ODR_HZ_0200 = 0x06, //18uA@LP
	ODR_HZ_0400 = 0x07, //36uA@LP
	ODR_HZ_1344 = 0x09, //--
	ODR_HZ_LP1620 = 0x08, //100uA@LP
	ODR_HZ_LP5376 = ODR_HZ_1344, //185uA@LP
};

typedef struct {
	const spi_bus_t *spi;
	unsigned gpio_cs;
} lis_t;

#define LIS_CFG_DEF { \
	.spi = &spi1, \
}

void lis_init_bus(const lis_t *chip); //for spi sharing purpose
int lis_init(const lis_t *chip);

#endif /*__LISXDH_H_*/

