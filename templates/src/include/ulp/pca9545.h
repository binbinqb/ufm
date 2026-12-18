/*
 *  miaofng@2023-07-04 simplify api for ulp8 platform
 */
#ifndef __PCA9545_H__
#define __PCA9545_H__

#include "ulp/i2c.h"

#define PCA9545_CHIPS_MAX 4 //a0-1
#define PCA9545_BPS_MAX 400000

typedef struct {
	const i2c_bus_t *bus;
	int idx : 2; //A1, A0
} pca9545_t;

/*set/get channel switch, ch_list := 1|2|4|8*/
int pca9545_set(const pca9545_t *chip, int ch_list);
int pca9545_get(const pca9545_t *chip, int *ch_list);

/*poll channel irq status*/
int pca9545_poll(const pca9545_t *chip, int *ch_list);

#endif /*__PCA9545_H__*/
