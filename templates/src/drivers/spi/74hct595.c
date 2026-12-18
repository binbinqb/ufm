/*
 * dusk@2011 initial version
 * - interface: spi, 40Mhz, 16bit, CPOL=0(sck low idle), CPHA=0(LATch at 1st edge/rising edge of sck), msb first
 * miaofng@2019-9-23
 * - new api: nxp_74hct595_write_and_LATch()
 * - add gpio handling
 * miaofng@2021-06-28 simplify api for ulp8 platform
 *
*/

#include "ulp/sys.h"
#include "ulp/74hct595.h"
#include "ulp/spi.h"
#include "ulp/gpio.h"

#define STCP(lvl) gpio_set_h(chip->gpio_stcp, lvl)
#define NOEN(lvl) if(chip->gpio_noen != GPIO_NONE) gpio_set_h(chip->gpio_noen, lvl)
#define NRST(lvl) if(chip->gpio_nrst != GPIO_NONE) gpio_set_h(chip->gpio_nrst, lvl)

void hc595_init(const hc595_t *chip)
{
	spi_cfg_t cfg = {
		.cpol = 0,
		.cpha = 0,
		.bits = 8,
		.bseq = 1,
		.freq = 1000000,
	};

	chip->spi->init(&cfg);
	NOEN(1);
	STCP(0);
	NRST(1);
}

void hc595_write_and_latch(const hc595_t *chip, const void *p, int bytes)
{
	const spi_bus_t *spi = chip->spi;
	const uint8_t *pbyte = p;
	for(int i = 0; i < bytes; i ++) {
		spi->send(pbyte[bytes - i - 1]);
	}

	STCP(1);
	STCP(0);
}

void hc595_out_enable(const hc595_t *chip, int yes)
{
	sys_assert(chip->gpio_noen != GPIO_NONE);
	NOEN(yes ? 0 : 1);
}

void hc595_reg_reset(const hc595_t *chip)
{
	sys_assert(chip->gpio_nrst != GPIO_NONE);
	NRST(0);
	NRST(1);
	STCP(1);
	STCP(0);
}

#if 1
#include "shell/cmd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__weak const hc595_t *hc595_debug = NULL;

static int cmd_hc595_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"hc595 0x01 chip2 ..		write vals in hex\n"
	};

	if(argc < 2) {
		printf(usage);
		return 0;
	}

	if(hc595_debug == NULL) {
		cmd_return_e_cnds("operation refused dueto hc595_debug == NULL\n");
	}

	uint8_t data[CONFIG_SHELL_NR_PARA_MAX];
	int temp, nr_of_chip = argc - 1;
	const char *emsg = CMD_ERR_PARA;
	sys_verify(argc >= 2);

	for(int i = 0; i < nr_of_chip; i ++) {
		sys_verify(sscanf(argv[1 + i], "%x", &temp) > 0);
		data[i] = (uint8_t) temp;
	}

	hc595_write_and_latch(hc595_debug, data, nr_of_chip);
	hc595_out_enable(hc595_debug, 1);
	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_hc595 = {"hc595", cmd_hc595_func, "hc595 cmd"};
DECLARE_SHELL_CMD(cmd_hc595)
#endif
