/*
 *	dusk@2011 initial version
 *	interface: CPOL=0(sck low idle), CPHA=0(latch at 1st edge/rising edge of sck), msb first
*/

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
	int slave = 0x40 | ((addr & 0x07) << 1);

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

	wreg(REG_INVP0, 0x00);
	wreg(REG_INVP1, 0x00);
	wreg(REG_OUTE0, 0xff); //default = input
	wreg(REG_OUTE1, 0xff);

error:
	return chip;
}

int pca955x_out_enable(pca955x_t *chip, int pin, int yes)
{
	int msk = 1 << pin;
	int ecode = -1;

	chip->dir &= ~msk;
	if(!yes) chip->dir |= msk;
	if(pin & 0x08)
		sys_verify(!wreg(REG_OUTE1, chip->dir >> 8));
	else
		sys_verify(!wreg(REG_OUTE0, chip->dir >> 0));

	ecode = 0;
error:
	return ecode;
}

int pca955x_set(pca955x_t *chip, int pin, int yes)
{
	int msk = 1 << pin;
	int ecode = -1;

	chip->out &= ~msk;
	if(yes) chip->out |= msk;
	if(pin & 0x08)
		sys_verify(!wreg(REG_ODAT1, chip->out >> 8));
	else
		sys_verify(!wreg(REG_ODAT0, chip->out >> 0));

	ecode = 0;
error:
	return ecode;
}

int pca955x_get(pca955x_t *chip, int pin, int *yes)
{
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

		*yes = (idata & msk) ? 1 : 0;
	}
	else {
		//gpio mode = out
		*yes = (chip->out & msk) ? 1 : 0;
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
