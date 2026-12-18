/*
 *  miaofng@2021-06-28 simplify api for ulp8 platform
 */
#ifndef __PCA955X_H__
#define __PCA955X_H__

#include "ulp/i2c.h"

#define PCA9555_CHIPS_MAX 8 //a0-2
#define PCA9555_BPS_MAX 400000

typedef struct {
	const i2c_bus_t *bus;
	uint32_t slave : 8; //addr with r/w bit = 0
	uint16_t dir; //1->input
	uint16_t out;
} pca955x_t;

/*addr := [0, 7]*/
pca955x_t *pca9555_init(const i2c_bus_t *i2c, int addr);

/*pin := [0, 15], in case of read:
gpi: read from chip
gpo: read from cache
*/
int pca955x_out_enable(pca955x_t *chip, int pin, int yes);
int pca955x_set(pca955x_t *chip, int pin, int yes);
int pca955x_get(pca955x_t *chip, int pin, int *yes);

/*yes = (port1 << 8) | port0
read from cache in case of gpo*/
int pca955x_read(pca955x_t *chip, uint16_t *yes);

#endif /*__PCA955X_H__*/
