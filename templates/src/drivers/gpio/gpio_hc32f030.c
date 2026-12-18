/*
*
*  miaofng@2016-09-12 routine for usbhub ctrl board v2.x
*  miaofng@2017-07-15 remove hash algo
*  miaofng@2019-01-17 port to stm8
*  miaofng@2019-04-29 port to stm32l431
*  miaofng@2021-01-12 port to hc32f030
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "common/bitops.h"
#include "ulp/gpio.h"
#include "sysctrl.h"
#include "gpio.h"

typedef struct {
	__IO uint32_t DIR; //1->IN
	__IO uint32_t IN;
	__IO uint32_t OUT;
	__IO uint32_t ADS; //1->ANALOG
	__IO uint32_t BSET;
	__IO uint32_t BCLR;
	__IO uint32_t BSETCLR;
	__IO uint32_t DR; //1->LOW DRIVE CAP
	__IO uint32_t PU;
	__IO uint32_t PD;
	__IO uint32_t OD;
	__IO uint32_t HIE;
	__IO uint32_t LIE;
	__IO uint32_t RIE;
	__IO uint32_t FIE;
} GPIO_TypeDef;

#define GPIOA (GPIO_TypeDef *)(&M0P_GPIO->PADIR)
#define GPIOB (GPIO_TypeDef *)(&M0P_GPIO->PBDIR)
#define GPIOC (GPIO_TypeDef *)(&M0P_GPIO->PCDIR)
#define GPIOD (GPIO_TypeDef *)(&M0P_GPIO->PDDIR)

static int gpio_port_idx(const char *bind)
{
	char port = bind[1];
	return port - 'A';
}

//bind := "PA0" or "PB10"
static GPIO_TypeDef *gpio_port(const char *bind)
{
	GPIO_TypeDef *port_list[] = {
		GPIOA, GPIOB, GPIOC, GPIOD,
	};

	char port = bind[1];
	sys_assert((port >= 'A') && (port <= 'D'));
	return port_list[port - 'A'];
}

//bind := "PA0" or "PB10"
static int gpio_pin(const char *bind)
{
	int pin = atoi(&bind[2]);
	return pin;
}

//bind := "PA0" or "PB10"
static int gpio_msk(const char *bind)
{
	int pin = atoi(&bind[2]);
	int mask = 1 << pin;
	return mask;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	int high0 = GPIOn->OUT & msk ? 1 : 0;
	#if 0
	GPIOn->OUT &= ~ msk;
	if(high) GPIOn->OUT |= msk;
	#else
	if(high) GPIOn->BSET = msk;
	else GPIOn->BCLR = msk;
	#endif
	return high0;
}

static int gpio_inv_hw(const gpio_t *gpio)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	int high = GPIOn->OUT & msk ? 1 : 0;
	#if 0
	if(high) GPIOn->OUT &= ~ msk;
	else GPIOn->OUT |= msk;
	#else
	if(high) GPIOn->BCLR = msk;
	else GPIOn->BSET = msk;
	#endif
	return high;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	int high = GPIOn->IN & msk ? 1 : 0;
	return high;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	sys_assert(gpio != NULL);
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	int pin = gpio_pin(gpio->bind);

	Sysctrl_SetPeripheralGate(SysctrlPeripheralGpio, 1);

	//AFx Config
	__IO uint32_t *PXNN_SEL = &M0P_GPIO->PA00_SEL;
	int offset = gpio_port_idx(gpio->bind) * 16 + gpio_pin(gpio->bind);
	PXNN_SEL += offset;
	*PXNN_SEL = gpio->afx;

	#define _SET(reg) ((reg) |= msk)
	#define _CLR(reg) ((reg) &= ~msk)

	//init to default
	_CLR(GPIOn->ADS);
	_CLR(GPIOn->DR);
	_CLR(GPIOn->PU);
	_CLR(GPIOn->PD);
	_CLR(GPIOn->OD);
	_CLR(GPIOn->HIE);
	_CLR(GPIOn->LIE);
	_CLR(GPIOn->RIE);
	_CLR(GPIOn->FIE);

	switch(gpio->mode) {
	case GPIO_AIN:
		_SET(GPIOn->DIR);
		_SET(GPIOn->ADS);
		break;
	case GPIO_DIN:
		_SET(GPIOn->DIR);
		break;
	case GPIO_IPU:
	case GPIO_QPU:
		_SET(GPIOn->DIR);
		_SET(GPIOn->PU);
		if(gpio->mode == GPIO_QPU) { //fall going trig
			_SET(GPIOn->FIE);
		}
		break;
	case GPIO_IPD:
	case GPIO_QPD:
		_SET(GPIOn->DIR);
		_SET(GPIOn->PD);
		if(gpio->mode == GPIO_QPD) { //upgoing trig
			_SET(GPIOn->RIE);
		}
		break;
	case GPIO_PP0:
	case GPIO_PP1:
		_CLR(GPIOn->DIR);
		if(gpio->mode == GPIO_PP1) gpio_set_hw(gpio, 1 ^ gpio->invt);
		else gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;
	case GPIO_OD0:
	case GPIO_OD1:
		_CLR(GPIOn->DIR);
		_CLR(GPIOn->OD);
		if(gpio->mode == GPIO_OD1) gpio_set_hw(gpio, 1 ^ gpio->invt);
		else gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;
	default:
		sys_assert(1 == 0); //gpio mode unsupport
	}
	return 0;
}

const gpio_drv_t gpio_def = {
	.name = "hc32f030",
	.init = NULL,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.inv = gpio_inv_hw,
	.get = gpio_get_hw,
};
