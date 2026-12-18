/*
*
*  miaofng@2016-09-12 routine for usbhub ctrl board v2.x
*  miaofng@2017-07-15 remove hash algo
*  miaofng@2019-01-17 port to stm8
*
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "shell/shell.h"
#include "common/bitops.h"
#include "ulp/gpio.h"

//bind := "PA0" or "PB10"
static GPIO_TypeDef *gpio_port(const char *bind)
{
	GPIO_TypeDef *port_list[] = {
		GPIOA, GPIOB, GPIOC, GPIOD,
		GPIOE, GPIOF, GPIOG,
	};

	char port = bind[1];
	sys_assert((port >= 'A') && (port <= 'G'));
	return port_list[port - 'A'];
}

//bind := "PA0" or "PB10"
static char gpio_pin(const char *bind)
{
	int pin = atoi(&bind[2]);
	return pin;
}

//bind := "PA0" or "PB10"
static char gpio_msk(const char *bind)
{
	int pin = atoi(&bind[2]);
	char mask = 1 << pin;
	return mask;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	char msk = gpio_msk(gpio->bind);
	int high0 = GPIOn->ODR & msk ? 1 : 0;
	GPIOn->ODR &= ~ msk;
	if(high) GPIOn->ODR |= msk;
	return high0;
}

static int gpio_inv_hw(const gpio_t *gpio)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	char msk = gpio_msk(gpio->bind);
	int high = GPIOn->ODR & msk ? 1 : 0;
	if(high) GPIOn->ODR &= ~ msk;
	else GPIOn->ODR |= msk;
	return high;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	char msk = gpio_msk(gpio->bind);
	int high = GPIOn->IDR & msk ? 1 : 0;
	return high;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	sys_assert(gpio != NULL);
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	char msk = gpio_msk(gpio->bind);
	char pin = gpio_pin(gpio->bind);
	EXTI_Pin_TypeDef EXTI_Pin = (EXTI_Pin_TypeDef)(pin > 3 ? (((pin - 4) << 1) | 0x10) : (pin << 1));

	switch(gpio->mode) {
	case GPIO_AOUT:
	case GPIO_AIN:
	case GPIO_DIN:
		GPIOn->DDR &= ~msk; //ddr = in
		GPIOn->CR1 &= ~msk; //no pull-up
		GPIOn->CR2 &= ~msk; //irq = n
		break;
	case GPIO_IPD:
	case GPIO_QPD: //upgoing edge trig
		GPIOn->DDR &= ~msk; //ddr = in
		GPIOn->CR1 &= ~msk; //no pull-up
		GPIOn->CR2 &= ~msk; //irq = n
		if(gpio->mode == GPIO_QPD) {
			GPIOn->CR2 |= msk; //irq = y
			EXTI_SetPinSensitivity(EXTI_Pin, EXTI_Trigger_Rising);
		}
		break;
	case GPIO_IPU:
	case GPIO_QPU:
	case GPIO_QP0:
		GPIOn->DDR &= ~msk; //OUT
		GPIOn->CR1 |= msk; //IPU
		GPIOn->CR2 &= ~msk; //IRQ
		if(gpio->mode == GPIO_QPU) {
			GPIOn->CR2 |= msk; //IRQ
			EXTI_SetPinSensitivity(EXTI_Pin, EXTI_Trigger_Falling);
		}
		if(gpio->mode == GPIO_QP0) {
			GPIOn->CR2 |= msk; //IRQ
			EXTI_SetPinSensitivity(EXTI_Pin, EXTI_Trigger_Falling_Low);
		}
		break;
	case GPIO_PP0:
		GPIOn->DDR |= msk; //OUT
		GPIOn->CR1 |= msk; //PP
		GPIOn->CR2 |= msk; //10MHZ @ PP
		GPIOn->ODR &= ~msk;
		GPIOn->ODR |= (0 ^ gpio->invt) ? msk : 0;
		break;
	case GPIO_PP1:
		GPIOn->DDR |= msk; //OUT
		GPIOn->CR1 |= msk; //PP
		GPIOn->CR2 |= msk; //10MHZ @ PP
		GPIOn->ODR &= ~msk;
		GPIOn->ODR |= (1 ^ gpio->invt) ? msk : 0;
		break;
	case GPIO_OD0:
		GPIOn->DDR |= msk; //OUT
		GPIOn->CR1 &= ~msk; //PP
		//GPIOn->CR2 |= msk; //10MHZ @ PP
		GPIOn->ODR &= ~msk;
		GPIOn->ODR |= (0 ^ gpio->invt) ? msk : 0;
		break;
	case GPIO_OD1:
		GPIOn->DDR |= msk; //OUT
		GPIOn->CR1 &= ~msk; //PP
		//GPIOn->CR2 |= msk; //10MHZ @ PP
		GPIOn->ODR &= ~msk;
		GPIOn->ODR |= (1 ^ gpio->invt) ? msk : 0;
		break;
	default:
		sys_assert(1 == 0); //gpio mode unsupport
	}
	return 0;
}

const gpio_drv_t gpio_def = {
	.name = "stm8",
	.init = NULL,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.inv = gpio_inv_hw,
	.get = gpio_get_hw,
};
