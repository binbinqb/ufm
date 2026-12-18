/*
 *	2011@dusk initial version
 *		interface: spi, 40Mhz, 16bit
 *		CPOL=0(sck low idle)
 *		CPHA=0(latch at 1st edge/rising edge of sck)
 *		msb first
 *  2021-06-26@miaofng port to ulp8 platform
*/

#include "ulp/sys.h"
#include "ulp/mbi5025.h"
#include "ulp/spi.h"
#include "ulp/gpio.h"

/*
if u want to change the value MBI5025_KHZ,
pls refer to spi_ioctl() first
*/
#ifndef MBI5025_KHZ
#define MBI5025_KHZ 1000 //max 40MHz
#endif

/* note:
 - LE is high effective
 - OE is low effective
*/
#define LE(lvl) gpio_set_h(chip->gpio_le, (lvl))
#define OE(lvl) if(chip->gpio_oe != GPIO_NONE) gpio_set_h(chip->gpio_oe, (lvl))

void mbi5025_init(const mbi5025_t *chip)
{
	spi_cfg_t cfg = {
		.cpol = 0,
		.cpha = 0,
		.bits = 8,
		.bseq = 1,
		.freq = MBI5025_KHZ * 1000,
	};

	const spi_bus_t *spi = chip->spi;
	spi->init(&cfg);
	OE(1);
	LE(0);
}

/*note: mbi5025 is output inverted, so memory data format:
- 1->output=low level, 0->open drain
- little endian, mbi will output msb 1st
- first chip = low memory addr(this routine will output last word first)
*/
void mbi5025_write_and_latch(const mbi5025_t *chip, const void *p, int bytes)
{
	const spi_bus_t *spi = chip->spi;
	const uint8_t *pbyte = p;
	for(int i = 0; i < bytes; i ++) {
		spi->send(pbyte[bytes - i - 1]);
	}

	/*80Mhz@STM32L431, without udelay, LE pulse = 11.5uS
	which means gpio_set_h() is about 10uS*/
	LE(1);
	LE(0);
}

void mbi5025_out_enable(const mbi5025_t *chip, int yes)
{
	sys_assert(chip->gpio_oe != GPIO_NONE);
	OE(yes ? 0 : 1);
}

#if 1
#include "shell/cmd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__weak const mbi5025_t *mbi5025_debug = NULL;

static int cmd_mbi5025_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"mbi5025 0x0001 chip2 ..		write vals in hex\n"
	};

	if(argc < 2) {
		printf(usage);
		return 0;
	}

	if(mbi5025_debug == NULL) {
		cmd_return_e_cnds("operation refused dueto mbi5025_debug == NULL\n");
	}

	uint16_t data[CONFIG_SHELL_NR_PARA_MAX];
	int temp, nr_of_chip = argc - 1;
	const char *emsg = CMD_ERR_PARA;
	sys_verify(argc >= 2);

	for(int i = 0; i < nr_of_chip; i ++) {
		sys_verify(sscanf(argv[1 + i], "%x", &temp) > 0);
		data[i] = (uint16_t) temp;
	}

	mbi5025_write_and_latch(mbi5025_debug, data, nr_of_chip << 1);
	mbi5025_out_enable(mbi5025_debug, 1);
	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_mbi5025 = {"mbi5025", cmd_mbi5025_func, "mbi5025 cmd"};
DECLARE_SHELL_CMD(cmd_mbi5025)
#endif
