/*
*
* miaofng@2018-02-19 initial version for fdiox board
* note:
* 1, max support 8 pcs of mcp23s17 in parallel connection!
* 2, mcp23s17 output doesn't not support OD mode
*
*/

#include "ulp/sys.h"
#include "ulp/led.h"
#include <string.h>
#include <ctype.h>
#include "shell/shell.h"
#include "common/bitops.h"
#include "ulp/gpio.h"
#include "common/bitops.h"
#include "ulp/pca955x.h"
#include <intrinsics.h>
#include "ulp/i2c.h"

static pca955x_t *gpio_chip_list[32];
static const i2c_bus_t *gpio_chip_bus;

//#if CONFIG_GPIO_PCA955X_IRQ == 1
static uint16_t gpi_status[32];

int gpio_pca9555_on_update(void)
{
	int ecode = -1;
	pca955x_t *chip;
	for(int i = 0; i < 32; i ++) {
		chip = gpio_chip_list[i];
		if(chip && chip->dir) {
			//this chip has one or more gpi pins
			sys_verify(!pca955x_read(chip, &gpi_status[i]));
		}
	}

	ecode = 0;
error:
	return ecode;
}
//#endif

pca955x_t *gpio_pca9555_chip_get(int addr)
{
	pca955x_t *chip = NULL;
	sys_verify((addr >= 0) && (addr < 8));
	chip = gpio_chip_list[addr];

error:
	return chip;
}

void gpio_pca9555_init(const i2c_bus_t *bus)
{
	memset(gpio_chip_list, 0x00, sizeof(gpio_chip_list));
	gpio_chip_bus = bus;
}

static int gpio_init_chip(int addr)
{
	int ecode = -1;
	sys_verify((addr >= 0) && (addr < 8));
	if(gpio_chip_list[addr] == NULL) {
		pca955x_t *chip = pca9555_init(gpio_chip_bus, addr);
		sys_verify(chip != NULL);
		gpio_chip_list[addr] = chip;
	}

	ecode = 0;
error:
	return ecode;
}

//bind := "PCA9555#0:Q00" or "PCA9555#1:K10"
static int gpio_chip_addr(const char *bind)
{
	int addr = (bind[8] - '0');
	return addr;
}

pca955x_t* gpio_chip(const char *bind)
{
	int addr = gpio_chip_addr(bind);
	return gpio_chip_list[addr];
}

//note: idx@Q10=8, idx@Q11=9 ..
static int gpio_pin(const char *bind)
{
	int idx = atoi(&bind[11]);
	idx = (idx < 8) ? idx : (idx - 10 + 8);
	return idx;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	int pin = gpio_pin(gpio->bind);
	pca955x_t *chip = gpio_chip(gpio->bind);
	return pca955x_set(chip, pin, high);
}

static int gpio_get_hw(const gpio_t *gpio)
{
	int pin = gpio_pin(gpio->bind);
	pca955x_t *chip = gpio_chip(gpio->bind);
	int yes = 0;

#if CONFIG_GPIO_PCA955X_IRQ == 1
	if(IS_GPO(gpio->mode)) sys_assert(!pca955x_get(chip, pin, &yes));
	else {
		int idx = gpio_chip_addr(gpio->bind);
		int msk = 1 << pin;
		yes = (gpi_status[idx] & msk) ? 1 : 0;
	}
#else
	sys_assert(!pca955x_get(chip, pin, &yes));
#endif
	return yes;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	int pin = gpio_pin(gpio->bind);
	pca955x_t *chip = gpio_chip(gpio->bind);
	if(chip == NULL) {
		int addr = gpio_chip_addr(gpio->bind);
		sys_assert(!gpio_init_chip(addr));
		chip = gpio_chip(gpio->bind);
	}

	switch(gpio->mode) {
	case GPIO_IPU:
		pca955x_out_enable(chip, pin, 0);
		break;
	case GPIO_PP0:
		pca955x_out_enable(chip, pin, 1);
		gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;
	case GPIO_PP1:
		pca955x_out_enable(chip, pin, 1);
		gpio_set_hw(gpio, 1 ^ gpio->invt);
		break;
	default:
		sys_assert(1 == 0); //mode unsupported!
	}

	return 0;
}

const gpio_drv_t gpio_pca9555 = {
	.name = "PCA9555",
	.init = NULL,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.get = gpio_get_hw,
};
