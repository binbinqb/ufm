/*
*
* miaofng@2022-09-12 dummy gpio driver
*
*/

#include "ulp/sys.h"
#include "ulp/led.h"
#include <string.h>
#include <ctype.h>
#include "shell/shell.h"
#include "common/bitops.h"
#include "ulp/gpio.h"

static const gpio_dummy_t *gpio_chip = NULL;
static uint8_t *gpio_imag = NULL;
static uint8_t imag_size = 4;

void gpio_dummy_init(const gpio_dummy_t *chip, void *imag, int bytes)
{
	gpio_chip = chip;
	gpio_imag = imag;
	imag_size = bytes;
}

static int gpio_init_hw(void)
{
	int ecode = 0;
	if(gpio_imag == NULL) gpio_imag = sys_malloc(imag_size);
	memset(gpio_imag, 0x00, imag_size);
	if(gpio_chip && gpio_chip->init)
		ecode = gpio_chip->init();
	return ecode;
}

//bind := "DUMMY0" or "DUMMY00"
static int gpio_pin(const char *bind)
{
	return atoi(&bind[5]);
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	int ecode = -1;
	int pin = gpio_pin(gpio->bind);

	if(gpio_chip && gpio_chip->set) {
		sys_verify(!gpio_chip->set(pin, high));
	}

	if(high) bit_set(pin, gpio_imag);
	else bit_clr(pin, gpio_imag);
	ecode = 0;
error:
	return ecode;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	int pin = gpio_pin(gpio->bind);
	int yes = bit_get(pin, gpio_imag);
	if(gpio_chip && gpio_chip->get) {
		yes = gpio_chip->get(pin);
		if(yes) bit_set(pin, gpio_imag);
		else bit_clr(pin, gpio_imag);
	}
	return yes;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	int pin = gpio_pin(gpio->bind);
	sys_assert(pin < (imag_size << 3));

	switch(gpio->mode) {
	case GPIO_PP0: gpio_set_hw(gpio, 0 ^ gpio->invt); break;
	case GPIO_PP1: gpio_set_hw(gpio, 1 ^ gpio->invt); break;
	default:
		sys_assert(1 == 0); //mode unsupported!
	}

	return 0;
}

const gpio_drv_t gpio_dummy = {
	.name = "DUMMY",
	.init = gpio_init_hw,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.get = gpio_get_hw,
};
