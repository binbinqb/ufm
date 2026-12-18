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
#include "ulp/74hct595.h"
#include "common/bitops.h"
#include <intrinsics.h>

//pls do not access them directly, try to use: gpio_port()
static const hc595_t *gpio_chip = NULL;
static uint8_t *gpio_imag;
static uint8_t imag_size;

static void update_image(void)
{
	//__disable_interrupt();
	hc595_write_and_latch(gpio_chip, gpio_imag, imag_size);
	//__enable_interrupt();
}

void gpio_hc595_init(const hc595_t *chip, void *image, int bytes)
{
	gpio_chip = chip;
	gpio_imag = image;
	imag_size = (uint8_t) bytes;
	memset(gpio_imag, 0x00, imag_size);
}

static int gpio_init_hw(void)
{
	int ecode = -1;
	if(gpio_chip) {
		hc595_init(gpio_chip);
		update_image();
		ecode = 0;
	}
	return ecode;
}

//bind := "HC595#0:Qxx" or "HC595#0:Kxx", such as: "HC595#1:Q01"
static int gpio_pin(const char *bind)
{
	int chip_idx = (bind[6] - '0') << 3;
	return chip_idx + atoi(&bind[9]);
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	int pin = gpio_pin(gpio->bind);
	if(high) bit_set(pin, gpio_imag);
	else bit_clr(pin, gpio_imag);
	update_image();
	return 0;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	int pin = gpio_pin(gpio->bind);
	int yes = bit_get(pin, gpio_imag);
	return yes;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	int pin = gpio_pin(gpio->bind);

	//gpio_hc595_init been called???
	sys_assert(pin < (imag_size << 3));

	switch(gpio->mode) {
	case GPIO_PP0: gpio_set_hw(gpio, 0 ^ gpio->invt); break;
	case GPIO_PP1: gpio_set_hw(gpio, 1 ^ gpio->invt); break;
	default:
		sys_assert(1 == 0); //mode unsupported!
	}

	return 0;
}

const gpio_drv_t gpio_hc595 = {
	.name = "HC595",
	.init = gpio_init_hw,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.get = gpio_get_hw,
};
