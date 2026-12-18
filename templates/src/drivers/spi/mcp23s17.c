/*
 *	dusk@2011 initial version
 *	interface: CPOL=0(sck low idle), CPHA=0(latch at 1st edge/rising edge of sck), msb first
*/

#include "ulp/sys.h"
#include "ulp/mcp23s17.h"
#include "ulp/spi.h"
#include "ulp/gpio.h"

#define OPCODE_WRITE(chip)	(0x40 | (chip->hwaddr << 1))
#define OPCODE_READ(chip)	(0x41 | (chip->hwaddr << 1))

int mcp23s17_Init(const mcp23s17_t *chip)
{
	spi_cfg_t cfg = {
		.cpol = 0,
		.cpha = 0,
		.bits = 8,
		.bseq = 1,
		.freq = 9000000,
		//.csel = 1,
	};

	if (chip->option & MCP23S17_HIGH_SPEED) {
		cfg.freq = 9000000;		//9MHz
	}
	else if(chip->option & MCP23S17_LOW_SPEED) {
		cfg.freq = 500000;		//500KHz
	}
	else {
		uint32_t hz = (uint32_t)(chip->ck_mhz * 1e6);
		hz = (hz <= 0) ? (uint32_t)500e3 : hz;
		cfg.freq = hz;
	}
	chip->bus->init(&cfg);

	//ioconfig reg config
	mcp23s17_WriteByte(chip, ADDR_IOCON, 0x08);
	unsigned char regv = 0;
	mcp23s17_ReadByte(chip, ADDR_IOCON, &regv);
	if(regv != 0x08) {
		//chip exist? or clk too high?
		return -1;
	}

	//porta config
	if (chip->option & MCP23017_PORTA_OUT) {
		mcp23s17_WriteByte(chip, ADDR_IODIRA, 0x00);
	} else {
		mcp23s17_WriteByte(chip, ADDR_IODIRA, 0xff);
		mcp23s17_WriteByte(chip, ADDR_GPPUA, 0xff);
	}

	//portb config
	if (chip->option & MCP23017_PORTB_OUT) {
		mcp23s17_WriteByte(chip, ADDR_IODIRB, 0x00);
	} else {
		mcp23s17_WriteByte(chip, ADDR_IODIRB, 0xff);
		mcp23s17_WriteByte(chip, ADDR_GPPUB, 0xff);
	}
	return 0;
}

int mcp23s17_WriteByte(const mcp23s17_t *chip, unsigned char addr, unsigned char data)
{
	gpio_set_h(chip->gpio_csel, 0);
	chip->bus->send(OPCODE_WRITE(chip));
	chip->bus->send(addr);
	chip->bus->send(data);
	gpio_set_h(chip->gpio_csel, 1);
	return 0;
}

int mcp23s17_ReadByte(const mcp23s17_t *chip, unsigned char addr, unsigned char *pdata)
{
	gpio_set_h(chip->gpio_csel, 0);
	chip->bus->send(OPCODE_READ(chip));
	chip->bus->send(addr);
	*pdata = chip->bus->send(0x00);
	gpio_set_h(chip->gpio_csel, 1);
	return 0;
}
