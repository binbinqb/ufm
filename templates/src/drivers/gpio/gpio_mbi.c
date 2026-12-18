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
#include "ulp/mbi5025.h"
#include "common/bitops.h"

//pls do not access them directly, try to use: gpio_port()
static const mbi5025_t *gpio_chip = NULL;
static uint8_t *gpio_imag;
static uint8_t imag_size;

static void update_image(void)
{
	mbi5025_write_and_latch(gpio_chip, gpio_imag, imag_size);
}

void gpio_mbi_init(const mbi5025_t *chip, void *image, int bytes)
{
	gpio_chip = chip;
	gpio_imag = image;
	imag_size = (uint8_t) bytes;
	memset(gpio_imag, 0x00, imag_size);
}

static int gpio_init_hw(void)
{
	if(gpio_chip) {
		mbi5025_init(gpio_chip);
		update_image();
	}
	return 0;
}

//bind := "MBI#n:Qxx" or "MBI#n:Kxx", such as: "MBI#0:Q01"
static int gpio_pin(const char *bind)
{
	int chip_idx = (bind[4] - '0') << 4;
	return chip_idx + atoi(&bind[7]);
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	/*note: mbi chip has output inverted function
	so write 1 = low level, write 0 = open drain
	we do inverted polar in soft here*/
	int pin = gpio_pin(gpio->bind);
	if(high) bit_clr(pin, gpio_imag);
	else bit_set(pin, gpio_imag);
	update_image();
	return 0;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	/*note: mbi chip has output inverted function*/
	int pin = gpio_pin(gpio->bind);
	int yes = bit_get(pin, gpio_imag);
	return !yes;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	int pin = gpio_pin(gpio->bind);

	//gpio_mbi_init been called???
	sys_assert(pin < (imag_size << 3));

	switch(gpio->mode) {
	case GPIO_OD0: gpio_set_hw(gpio, 0 ^ gpio->invt); break;
	case GPIO_OD1: gpio_set_hw(gpio, 1 ^ gpio->invt); break;
	default:
		sys_assert(1 == 0); //mode unsupported!
	}

	return 0;
}

const gpio_drv_t gpio_mbi = {
	.name = "MBI",
	.init = gpio_init_hw,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.get = gpio_get_hw,
};
