/*
 *	dusk@2011 initial version
 *	interface: CPOL=0(sck low idle), CPHA=0(latch at 1st edge/rising edge of sck), msb first
*/

#include "ulp/sys.h"
#include "ulp/i2c.h"
#include "ulp/pca9545.h"

int pca9545_set(const pca9545_t *chip, int ch_list)
{
	const i2c_bus_t *i2c = chip->bus;
	int slave = 0xE0 | (chip->idx << 1);
	int rgctl = ch_list & 0x0F;
	return i2c->wbuf(slave, 0xAD, 0, &rgctl, 1);
}

int pca9545_get(const pca9545_t *chip, int *ch_list)
{
	const i2c_bus_t *i2c = chip->bus;
	int slave = 0xE0 | (chip->idx << 1);
	int rgctl = 0;
	int ecode = i2c->rbuf(slave, 0xAD, 0, &rgctl, 1);
	if(!ecode) {
		*ch_list = rgctl >> 0;
	}
	return ecode;
}

int pca9545_poll(const pca9545_t *chip, int *ch_list)
{
	const i2c_bus_t *i2c = chip->bus;
	int slave = 0xE0 | (chip->idx << 1);
	int rgctl = 0;
	int ecode = i2c->rbuf(slave, 0xAD, 0, &rgctl, 1);
	if(!ecode) {
		*ch_list = rgctl >> 4;
	}
	return ecode;
}
