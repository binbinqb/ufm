/*
 * 	dusk@2011 initial version
 *  miaofng@2021-06-28 simplify api for ulp8 platform
 */
#ifndef __74HCT595_H_
#define __74HCT595_H_

#include "ulp/spi.h"

typedef struct {
	const spi_bus_t *spi;
	int gpio_stcp; //storage register clock input
	int gpio_noen; //output enable input (active LOW)
	int gpio_nrst; //master reset (active LOW)
} hc595_t;

void hc595_init(const hc595_t *chip);
void hc595_write_and_latch(const hc595_t *chip, const void *p, int bytes);
void hc595_out_enable(const hc595_t *chip, int yes);
void hc595_reg_reset(const hc595_t *chip);

extern const hc595_t *hc595_debug;
#endif /*__74HCT595_H_*/
