/*
*
*  miaofng@2016-09-12 routine for usbhub ctrl board v2.x
*  miaofng@2017-07-15 remove hash algo
*  miaofng@2019-01-17 port to stm8
*  miaofng@2019-04-29 port to stm32l431
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "shell/shell.h"
#include "common/bitops.h"
#include "ulp/gpio.h"

#include "stm32l4xx_ll_bus.h"
#include "stm32l4xx_ll_system.h"
#include "stm32l4xx_ll_gpio.h"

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
		GPIOE, GPIOH,
	};

	char port = bind[1];
	sys_assert((port >= 'A') && (port <= 'H'));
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
	int high0 = GPIOn->ODR & msk ? 1 : 0;
	#if 0
	GPIOn->ODR &= ~ msk;
	if(high) GPIOn->ODR |= msk;
	#else
	if(high) GPIOn->BSRR = msk;
	else GPIOn->BRR = msk;
	#endif
	return high0;
}

static int gpio_inv_hw(const gpio_t *gpio)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	int high = GPIOn->ODR & msk ? 1 : 0;
	if(high) GPIOn->ODR &= ~ msk;
	else GPIOn->ODR |= msk;
	return high;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	int high = GPIOn->IDR & msk ? 1 : 0;
	return high;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	sys_assert(gpio != NULL);
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	int pin = gpio_pin(gpio->bind);
	int msk11 = 0x03 << (pin + pin);

	struct {
		GPIO_TypeDef *port;
		int periph;
	} periph_list[] = {
		{GPIOA, LL_AHB2_GRP1_PERIPH_GPIOA},
		{GPIOB, LL_AHB2_GRP1_PERIPH_GPIOB},
		{GPIOC, LL_AHB2_GRP1_PERIPH_GPIOC},
		{GPIOD, LL_AHB2_GRP1_PERIPH_GPIOD},
		{GPIOE, LL_AHB2_GRP1_PERIPH_GPIOE},
		{GPIOH, LL_AHB2_GRP1_PERIPH_GPIOH},
	};

	for(int i = 0; i < sizeof(periph_list) / sizeof(periph_list[0]); i ++) {
		if(periph_list[i].port == GPIOn) {
			LL_AHB2_GRP1_EnableClock(periph_list[i].periph);
		}
	}

	//AFx Settings
	if(msk & 0xFF) LL_GPIO_SetAFPin_0_7(GPIOn, msk, gpio->afx);
	else LL_GPIO_SetAFPin_8_15(GPIOn, msk, gpio->afx);

	if((gpio->mode == GPIO_QPU) || (gpio->mode == GPIO_QPD)) {
		uint32_t ll_line[] = {
			LL_SYSCFG_EXTI_LINE0, LL_SYSCFG_EXTI_LINE1, LL_SYSCFG_EXTI_LINE2, LL_SYSCFG_EXTI_LINE3,
			LL_SYSCFG_EXTI_LINE4, LL_SYSCFG_EXTI_LINE5, LL_SYSCFG_EXTI_LINE6, LL_SYSCFG_EXTI_LINE7,
			LL_SYSCFG_EXTI_LINE8, LL_SYSCFG_EXTI_LINE9, LL_SYSCFG_EXTI_LINE10, LL_SYSCFG_EXTI_LINE11,
			LL_SYSCFG_EXTI_LINE12, LL_SYSCFG_EXTI_LINE13, LL_SYSCFG_EXTI_LINE14, LL_SYSCFG_EXTI_LINE15
		};
		LL_SYSCFG_SetEXTISource(gpio_port_idx(gpio->bind), ll_line[pin]);
	}

	switch(gpio->mode) {
	case GPIO_AIN:
	case GPIO_AOUT:
		GPIOn->MODER &= ~ msk11;
		GPIOn->MODER |= 0x03 << (pin + pin);
		GPIOn->PUPDR &= ~msk11;
		break;
	case GPIO_DIN:
		GPIOn->MODER &= ~ msk11;
		GPIOn->MODER |= 0x00 << (pin + pin);
		GPIOn->PUPDR &= ~msk11;
		break;
	case GPIO_IPU:
	case GPIO_QPU:
		GPIOn->MODER &= ~ msk11;
		GPIOn->MODER |= 0x00 << (pin + pin);
		GPIOn->PUPDR &= ~msk11;
		GPIOn->PUPDR |= 0x01 << (pin + pin);
		if(gpio->mode == GPIO_QPU) { //fall going trig
			EXTI->IMR1 |= msk;
			EXTI->RTSR1 &= ~msk;
			EXTI->FTSR1 |= msk;
		}
		break;
	case GPIO_IPD:
	case GPIO_QPD:
		GPIOn->MODER &= ~ msk11;
		GPIOn->MODER |= 0x00 << (pin + pin);
		GPIOn->PUPDR &= ~msk11;
		GPIOn->PUPDR |= 0x02 << (pin + pin);
		if(gpio->mode == GPIO_QPD) { //upgoing trig
			EXTI->IMR1 |= msk;
			EXTI->RTSR1 |= msk;
			EXTI->FTSR1 &= ~msk;
		}
		break;
	case GPIO_AFIN:
		GPIOn->MODER &= ~ msk11;
		GPIOn->MODER |= 0x02 << (pin + pin);
		GPIOn->PUPDR &= ~msk11;
		break;
	case GPIO_AFPP:
		GPIOn->MODER &= ~ msk11;
		GPIOn->MODER |= 0x02 << (pin + pin);
		GPIOn->OTYPER &= ~msk;
		GPIOn->OSPEEDR |= 0x03 << (pin + pin);
		GPIOn->PUPDR &= ~msk11;
		break;
	case GPIO_PP0:
	case GPIO_PP1:
		GPIOn->MODER &= ~ msk11;
		GPIOn->MODER |= 0x01 << (pin + pin);
		GPIOn->OTYPER &= ~msk;
		GPIOn->OSPEEDR |= 0x03 << (pin + pin);
		GPIOn->PUPDR &= ~msk11;
		if(gpio->mode == GPIO_PP1) gpio_set_hw(gpio, 1 ^ gpio->invt);
		else gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;
	case GPIO_OD0:
	case GPIO_OD1:
		GPIOn->MODER &= ~ msk11;
		GPIOn->MODER |= 0x01 << (pin + pin);
		GPIOn->OTYPER |= msk;
		GPIOn->OSPEEDR |= 0x03 << (pin + pin);
		GPIOn->PUPDR &= ~msk11;
		GPIOn->PUPDR |= 0x01 << (pin + pin); //PULL-UP
		if(gpio->mode == GPIO_OD1) gpio_set_hw(gpio, 1 ^ gpio->invt);
		else gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;
	default:
		sys_assert(1 == 0); //gpio mode unsupport
	}
	return 0;
}

const gpio_drv_t gpio_def = {
	.name = "stm32l4",
	.init = NULL,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.inv = gpio_inv_hw,
	.get = gpio_get_hw,
};
