/**
 * @file gpio_pca955x.c
 * @brief GPIO adapter for PCA9555 expanders on one board I2C bus.
 * @author miaofng
 * @par History
 * 2018-02-19: Initial version for the fdiox board.
 */

#include <string.h>
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/pca955x.h"

static pca955x_t *gpio_chip_list[PCA9555_CHIPS_MAX];
static const i2c_bus_t *gpio_chip_bus;

static uint16_t gpi_status[PCA9555_CHIPS_MAX];
static uint8_t gpi_valid[PCA9555_CHIPS_MAX];

int gpio_pca9555_on_update(void)
{
	int rc = 0;
	for (int i = 0; i < PCA9555_CHIPS_MAX; ++i) {
		pca955x_t *chip = gpio_chip_list[i];
		if (chip && chip->dir) {
			gpi_valid[i] = pca955x_read(chip, &gpi_status[i]) == 0;
			if (!gpi_valid[i])
				rc = -1;
		}
	}
	return rc;
}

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
	memset(gpi_valid, 0, sizeof(gpi_valid));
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

/* The port letter is descriptive; the two digits encode bank and bit. */
static int gpio_chip_addr(const char *bind)
{
	if (!bind || strlen(bind) != 13 || strncmp(bind, "PCA9555#", 8))
		return -1;
	if (bind[8] < '0' || bind[8] > '7' || bind[9] != ':')
		return -1;
	return bind[8] - '0';
}

static int gpio_pin(const char *bind)
{
	if (gpio_chip_addr(bind) < 0)
		return -1;
	if (bind[11] < '0' || bind[11] > '1')
		return -1;
	if (bind[12] < '0' || bind[12] > '7')
		return -1;
	return (bind[11] - '0') * 8 + bind[12] - '0';
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	int addr = gpio_chip_addr(gpio->bind);
	int pin = gpio_pin(gpio->bind);
	if (pin < 0)
		return -1;
	return pca955x_set(gpio_chip_list[addr], pin, high);
}

static int gpio_get_hw(const gpio_t *gpio)
{
	int addr = gpio_chip_addr(gpio->bind);
	int pin = gpio_pin(gpio->bind);
	if (pin < 0 || !gpio_chip_list[addr])
		return -1;
#if CONFIG_GPIO_PCA955X_IRQ == 1
	if (!IS_GPO(gpio->mode)) {
		if (!gpi_valid[addr])
			return -1;
		return (gpi_status[addr] & (1u << pin)) != 0;
	}
#endif
	int yes;
	int rc = pca955x_get(gpio_chip_list[addr], pin, &yes);
	if (rc != 0)
		return -1;
	return yes;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	int addr = gpio_chip_addr(gpio->bind);
	int pin = gpio_pin(gpio->bind);
	if (pin < 0)
		return -1;
	if (gpio_init_chip(addr) != 0)
		return -1;
	pca955x_t *chip = gpio_chip_list[addr];

	if (gpio->mode == GPIO_IPU)
		return pca955x_out_enable(chip, pin, 0);
	if (gpio->mode != GPIO_PP0 && gpio->mode != GPIO_PP1)
		return -1;

	/* Input -> preload physical latch -> enable output. */
	int initial = (gpio->mode == GPIO_PP1) ^ gpio->invt;
	if (pca955x_set(chip, pin, initial) != 0)
		return -1;
	return pca955x_out_enable(chip, pin, 1);
}

const gpio_drv_t gpio_pca9555 = {
	.name = "PCA9555",
	.init = NULL,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.get = gpio_get_hw,
};
