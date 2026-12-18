/*
*
*  miaofng@2016-09-12 routine for usbhub ctrl board v2.x
*  miaofng@2017-07-15 remove hash algo
*  miaofng@2019-01-17 port to stm8
*  miaofng@2019-04-29 port to stm32l431
*  miaofng@2021-01-12 port to hc32f030
*  miaofng@2021-12-07 port to hc32f460
*  miaofng@2022-05-12 port to ch579
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "common/bitops.h"
#include "ulp/gpio.h"
#include "CH57x_gpio.h"
#include "ulp/gpio.h"

typedef struct {
	volatile uint32_t DIR;
	volatile uint32_t PIN; //pin status input
	volatile uint32_t OUT;
	volatile uint32_t CLR;
	volatile uint32_t PU;
	volatile uint32_t PD_DRV;
} gpio_port_t;

#define GPIOA (gpio_port_t *)(&R32_PA_DIR)
#define GPIOB (gpio_port_t *)(&R32_PB_DIR)

//bind := "PA0" or "PB10"
static gpio_port_t* gpio_port(const char *bind)
{
	gpio_port_t *port_list[] = {
		GPIOA, GPIOB,
	};

	char port = bind[1];
	sys_assert((port >= 'A') && (port <= 'B'));
	return port_list[port - 'A'];
}

//bind := "PA0" or "PB10"
static int gpio_pin(const char *bind)
{
	int idx = bind[2] - '0';
	if(bind[3]) {
		idx = idx * 10 + bind[3] - '0';
	}

	return idx; //atoi(&bind[2]);
}

#define gpio_msk(bind) \
	(1 << gpio_pin(bind))

static int gpio_init_hw(void)
{
#if CONFIG_GPIO_JTAG == 1
#endif
	return 0;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	gpio_port_t* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_pin(gpio->bind);
	if(high) GPIOx->OUT |= (1 << pin);
	else GPIOx->CLR = (1 << pin);
	return 0;
}

static int gpio_inv_hw(const gpio_t *gpio)
{
	gpio_port_t* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_pin(gpio->bind);
	GPIOx->OUT ^= (1 << pin);
	return 0;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	gpio_port_t* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_pin(gpio->bind);
	return GPIOx->PIN & (1 << pin);
}

static int gpio_config_hw(const gpio_t *gpio)
{
	sys_assert(gpio != NULL);
	gpio_port_t* GPIOx = gpio_port(gpio->bind);
	int pin_msk = gpio_msk(gpio->bind);

	int mode = -1;
	int irqm = -1;
	int olvl = -1;

	switch(gpio->mode) {
	case GPIO_AIN:
		mode = GPIO_ModeIN_Floating;
		break;
	case GPIO_DIN:
		mode = GPIO_ModeIN_Floating;
		break;
	case GPIO_IPU:
	case GPIO_QPU:
		mode = GPIO_ModeIN_PU;
		if(gpio->mode == GPIO_QPU) { //fall going trig
			irqm = GPIO_ITMode_LowLevel;
		}
		break;

	case GPIO_IPD:
	case GPIO_QPD:
		mode = GPIO_ModeIN_PD;
		if(gpio->mode == GPIO_QPD) { //upgoing trig
			irqm = GPIO_ITMode_HighLevel;
		}
		break;

	case GPIO_PP0:
	case GPIO_PP1:
		mode = GPIO_ModeOut_PP_20mA;
		olvl = (gpio->mode == GPIO_PP1) ? 1 : 0;
		break;

/* do not support OD mode
	case GPIO_OD0:
	case GPIO_OD1:
		mode = GPIO_ModeOut_PP_20mA;
		olvl = (gpio->mode == GPIO_PP1) ? 1 : 0;
		break;
*/

/*
	case GPIO_AFIN:
	case GPIO_AFPP:
		break;
*/

	default:
		sys_assert(1 == 0); //gpio mode unsupport
	}

	if(GPIOx == GPIOA) {
		if(mode >= 0) GPIOA_ModeCfg(pin_msk, (GPIOModeTypeDef)mode);
		if(irqm >= 0) GPIOA_ITModeCfg(pin_msk, (GPIOITModeTpDef)irqm);
	}
	else {
		if(mode >= 0) GPIOB_ModeCfg(pin_msk, (GPIOModeTypeDef)mode);
		if(irqm >= 0) GPIOB_ITModeCfg(pin_msk, (GPIOITModeTpDef)irqm);
	}

	if(olvl >= 0) gpio_set_hw(gpio, olvl ^ gpio->invt);
	return 0;
}

const gpio_drv_t gpio_def = {
	.name = "ch579",
	.init = gpio_init_hw,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.inv = gpio_inv_hw,
	.get = gpio_get_hw,
};
