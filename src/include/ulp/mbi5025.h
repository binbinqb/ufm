/*
 * 	dusk@2011 initial version
 *  2021-06-26@miaofng port to ulp8 platform
 */
#ifndef __MBI5025_H_
#define __MBI5025_H_

#include "ulp/spi.h"

typedef struct {
	const spi_bus_t *spi;
	int gpio_le;
	int gpio_oe; //=GPIO_NONE if not used
} mbi5025_t;

void mbi5025_init(const mbi5025_t *chip);
void mbi5025_write_and_latch(const mbi5025_t *chip, const void *p, int bytes);
void mbi5025_out_enable(const mbi5025_t *chip, int yes);

extern const mbi5025_t *mbi5025_debug;

#endif /*__MBI5025_H_*/
