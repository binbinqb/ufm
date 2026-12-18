/*
*
* miaofng@2018-02-19 initial version for fdiox board
* note:
* 1, max support 8 pcs of mcp23s17 in parallel connection!
* 2, mcp23s17 output doesn't not support OD mode
* 3, multi-thread is not allowed!!!
*
* miaofng@2020-06-20 add multiple iox board support, named as:
* mcpxx:Pyyy
* @xx:=00~07 => bus = 0, chip = 0..7
* @xx:=08~15 => bus = 1, chip = 0..7
* @xx:=15~23 => bus = 2, chip = 0..7
* @xx:=24~31 => bus = 3, chip = 0..7
*
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "shell/shell.h"
#include "common/bitops.h"
#include "ulp/gpio.h"
//#include "common/debounce.h"
#include "ulp/mcp23s17.h"

typedef struct {
	const mcp23s17_t *chip;
	int portx; //PA=>0, PB=>1
	int mcp_x; //0..31 32bit reset_flag
	int spi_x; //0..3, each spi at most 8chip, so at most 4 bus
} gpio_port_t;

//pls do not access them directly, try to use: gpio_port()
static mcp23s17_t gpio_chip_temp;
static gpio_port_t gpio_port_temp = {.chip = NULL};

//bit mask, indicates which mcp23s17 chip has been reset
static int gpio_chip_reset_flag;
static int gpio_chip_error_flag;

__weak int gpio_mcp_sel(int bus)
{
	return 0;
}

void gpio_mcp_init(const mcp23s17_t *mcp_bus)
{
	gpio_port_t *port = &gpio_port_temp;
	mcp23s17_t *chip = &gpio_chip_temp;

	port->chip = chip;
	memcpy(chip, mcp_bus, sizeof(mcp23s17_t));
	chip->option |= MCP23017_PORTA_IN;
	chip->option |= MCP23017_PORTB_IN;
	chip->hwaddr = 0;
	if(chip->ck_mhz <= 0) {
		//for fdplc project, according to experiment, max = 8MHz
		chip->ck_mhz = 5;
	}
	gpio_chip_reset_flag = 0;
	gpio_chip_error_flag = 0;
}

//bind := "mcp?:PAy" or "mcp?:PAyy", such as: "mcp0:PA01"
static const gpio_port_t *gpio_port(const char *bind)
{
	gpio_port_t *port = &gpio_port_temp;
	mcp23s17_t *chip = &gpio_chip_temp;

	//parse chip: 0-7
	port->mcp_x = atoi(&bind[3]);
	port->spi_x = port->mcp_x >> 3;
	chip->hwaddr = port->mcp_x & 0x07;

	//parse port: PA or PB
	port->portx = -1;
	const char *sport = strstr(bind, ":P");
	sys_assert(sport != NULL);
	port->portx = (sport[2] == 'A') ? 0 : port->portx;
	port->portx = (sport[2] == 'B') ? 1 : port->portx;
	return port;
}

//bind := "MCPx:PAy" or "MCPx:PAyy", such as: "mcp0:PA01"
static int gpio_pin(const char *bind)
{
	const char *sport = strstr(bind, ":P");
	sys_assert(sport != NULL);
	int pin = atoi(&sport[3]);
	int mask = 1 << pin;
	return mask;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	const gpio_port_t *port = gpio_port(gpio->bind);
	int mask = gpio_pin(gpio->bind);

	unsigned char addr;
	unsigned char regv = 0;

	//reg - olat
	gpio_mcp_sel(port->spi_x);
	addr = (unsigned char)(ADDR_OLATA + port->portx);
	mcp23s17_ReadByte(port->chip, addr, &regv);
	regv &= ~ mask;
	if(high ^ gpio->invt) regv |= mask;
	mcp23s17_WriteByte(port->chip, addr, regv);
	return 0;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	const gpio_port_t *port = gpio_port(gpio->bind);
	int mask = gpio_pin(gpio->bind);

	unsigned char addr = (unsigned char)(ADDR_GPIOA + port->portx);
	unsigned char regv = 0;

	gpio_mcp_sel(port->spi_x);
	mcp23s17_ReadByte(port->chip, addr, &regv);
	int yes = (regv & mask) ? 1 : 0;
	yes = yes ^ gpio->invt;
	return yes;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	const gpio_port_t *port = gpio_port(gpio->bind);
	int mask = gpio_pin(gpio->bind);
	const mcp23s17_t *chip = port->chip;
	int chip_addr = chip->hwaddr;

	sys_assert(port->chip != NULL); //gpio_mcp_init(..)?
	sys_assert(port->portx >= 0); //must be PA or PB
	sys_assert(chip_addr >= 0);
	sys_assert(chip_addr <= 7);

	int out = 0, ipu = 0, lvl = 0;
	switch(gpio->mode) {
	case GPIO_DIN: out = 0; ipu = 0; break;
	case GPIO_IPU: out = 0; ipu = 1; break;
	case GPIO_PP0: out = 1; lvl = 0; break;
	case GPIO_PP1: out = 1; lvl = 1; break;
	default:
		sys_assert(1 == 0); //mode unsupported!
	}

	int ecode = 0;
	gpio_mcp_sel(port->spi_x);
	if(gpio_chip_reset_flag & (1 << port->mcp_x)) {
		if(gpio_chip_error_flag & (1 << port->mcp_x)) {
			ecode = -1;
		}
	}
	else {
		//default: all = input, ipu = yes
		gpio_chip_reset_flag |= 1 << port->mcp_x;
		if(mcp23s17_Init(chip)) {
			gpio_chip_error_flag |= 1 << port->mcp_x;
			ecode = -1;
		}
	}

	//mcp reg access
	unsigned char addr;
	unsigned char regv = 0;

	//reg - olat
	addr = (unsigned char)(ADDR_OLATA + port->portx);
	mcp23s17_ReadByte(chip, addr, &regv);
	regv &= ~ mask;
	if(lvl ^ gpio->invt) regv |= mask;
	mcp23s17_WriteByte(chip, addr, regv);

	//reg - ipu
	addr = (unsigned char)(ADDR_GPPUA + port->portx);
	mcp23s17_ReadByte(chip, addr, &regv);
	regv &= ~ mask;
	if(ipu) regv |= mask;
	mcp23s17_WriteByte(chip, addr, regv);

	//reg - iodir
	addr = (unsigned char)(ADDR_IODIRA + port->portx);
	mcp23s17_ReadByte(chip, addr, &regv);
	regv &= ~ mask;
	if(!out) regv |= mask;
	mcp23s17_WriteByte(chip, addr, regv);
	return ecode;
}

const gpio_drv_t gpio_mcp = {
	.name = "mcp",
	.init = NULL,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.get = gpio_get_hw,
};
