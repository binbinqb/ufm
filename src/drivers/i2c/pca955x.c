/**
 * @file pca955x.c
 * @brief PCA9555 register access and last confirmed output latch image.
 * @author dusk
 * @par History
 * 2011: Initial version.
 */

#include <string.h>
#include "ulp/sys.h"
#include "ulp/i2c.h"
#include "ulp/pca955x.h"

enum {
	REG_IDAT0 = 0x00,
	REG_IDAT1,
	REG_ODAT0,
	REG_ODAT1,
	REG_INVP0,
	REG_INVP1,
	REG_OUTE0,
	REG_OUTE1,
};

#define wreg(reg, v) pca955x_wreg(chip, reg, v)
#define rreg(reg, p) pca955x_rreg(chip, reg, p)

static int pca955x_wreg(pca955x_t *chip, int reg, int val)
{
	const i2c_bus_t *i2c = chip->bus;
	return i2c->wbuf(chip->slave, reg, 1, &val, 1);
}

static int pca955x_rreg(pca955x_t *chip, int reg, int *pval)
{
	const i2c_bus_t *i2c = chip->bus;
	return i2c->rbuf(chip->slave, reg, 1, pval, 1);
}

pca955x_t *pca9555_init(const i2c_bus_t *i2c, int addr)
{
	pca955x_t *chip = NULL;
	if (!i2c || addr < 0 || addr >= PCA9555_CHIPS_MAX)
		return NULL;
	int slave = 0x40 | (addr << 1);

	/*detect chip exist or not*/
	sys_verify(!i2c->init(PCA9555_BPS_MAX));
	sys_verify(!i2c->poll(slave));

	{
		int sz = sizeof(pca955x_t);
		chip = sys_malloc(sz);
		sys_verify(chip != NULL);
		memset(chip, 0x00, sz);
		chip->dir = 0xffff; //default = all input
		chip->out = 0x0000;
	}

	chip->bus = i2c;
	chip->slave = slave;

	if (wreg(REG_INVP0, 0) != 0)
		goto fail;
	if (wreg(REG_INVP1, 0) != 0)
		goto fail;
	if (wreg(REG_OUTE0, 0xff) != 0)
		goto fail;
	if (wreg(REG_OUTE1, 0xff) != 0)
		goto fail;
	/* All pins are inputs; establish both output latches before use. */
	if (wreg(REG_ODAT0, 0) != 0)
		goto fail;
	if (wreg(REG_ODAT1, 0) != 0)
		goto fail;
	return chip;

fail:
	sys_free(chip);
	return NULL;

error:
	return chip;
}

/* The sibling pins share a register. Commit only a confirmed byte. */
static int write_pin(pca955x_t *chip, int pin, int high,
		     int reg, uint16_t *shadow)
{
	uint16_t mask = (uint16_t)(1u << pin);
	uint16_t next = *shadow & ~mask;
	if (high)
		next |= mask;

	uint8_t byte = (uint8_t)next;
	if (pin >= 8) {
		++reg;
		byte = (uint8_t)(next >> 8);
	}
	if (wreg(reg, byte) != 0)
		return -1;
	*shadow = next;
	return 0;
}

int pca955x_out_enable(pca955x_t *chip, int pin, int yes)
{
	if (!chip || pin < 0 || pin >= 16)
		return -1;
	return write_pin(chip, pin, !yes, REG_OUTE0, &chip->dir);
}

int pca955x_set(pca955x_t *chip, int pin, int yes)
{
	if (!chip || pin < 0 || pin >= 16)
		return -1;
	return write_pin(chip, pin, yes, REG_ODAT0, &chip->out);
}

int pca955x_get(pca955x_t *chip, int pin, int *yes)
{
	if (!chip || !yes || pin < 0 || pin >= 16)
		return -1;
	int msk = 1 << pin;
	int ecode = -1;
	int idata = 0;

	if(chip->dir & msk) {
		//gpio mode = input
		if(pin & 0x08) {
			sys_verify(!rreg(REG_IDAT1, &idata));
			idata <<= 8;
		}
		else {
			sys_verify(!rreg(REG_IDAT0, &idata));
		}

		*yes = (idata & msk) != 0;
	}
	else {
		//gpio mode = out
		*yes = (chip->out & msk) != 0;
	}

	ecode = 0;
error:
	return ecode;
}

int pca955x_read(pca955x_t *chip, uint16_t *yes)
{
	int ecode = -1;
	int idatas[2] = {0, 0};
	int data, idata;

	sys_verify(!rreg(REG_IDAT1, &idatas[1]));
	sys_verify(!rreg(REG_IDAT0, &idatas[0]));
	idata = (idatas[1] << 8) | idatas[0];

	/*output? return the data in shadow register*/
	data  =   chip->out;
	data &= ~ chip->dir;
	data |= (idata & chip->dir);
	if(yes) *yes = (uint16_t) data;

	ecode = 0;
error:
	return ecode;
}
