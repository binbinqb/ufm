/*
*
*  miaofng@2016-09-12 routine for usbhub ctrl board v2.x
*  miaofng@2017-07-15 remove hash algo
*  miaofng@2019-01-17 port to stm8
*  miaofng@2019-04-29 port to stm32l431
*  miaofng@2021-01-12 port to hc32f030
*  miaofng@2021-05-28 port to stm32f10x
*  miaofng@2022-02-08 port to stm32g0xx
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "common/bitops.h"
#include "ulp/gpio.h"
#include "stm32g0xx.h"
#include "stm32g0xx_ll_gpio.h"

//bind := "PA0" or "PB10"
static GPIO_TypeDef *gpio_port(const char *bind)
{
	GPIO_TypeDef * const port_list[] = {
#if STM32G071xx == 1
		GPIOA, GPIOB, GPIOC, GPIOD, 0, GPIOF
#elif STM32G030xx == 1
		GPIOA, GPIOB, GPIOC, GPIOD, 0, GPIOF
#else
		GPIOA, GPIOB, GPIOC, GPIOD, GPIOE, GPIOF
#endif
	};

	char port = bind[1];
	//sys_assert((port >= 'A') && (port <= 'D'));
	return port_list[port - 'A'];
}

//bind := "PA0" or "PB10"
static int gpio_pin(const char *bind)
{
#if 0
	int pin = atoi(&bind[2]);
#else
	int pin = bind[2] - '0';
	if(bind[3] != 0) {
		pin = pin * 10 + (bind[3] - '0');
	}
#endif
	return pin;
}

//bind := "PA0" or "PB10"
static inline int gpio_msk(const char *bind)
{
	int pin = gpio_pin(bind);
	int mask = 1 << pin;
	return mask;
}

static int gpio_init_hw(void)
{
#if CONFIG_GPIO_JTAG == 1
	//__HAL_RCC_AFIO_CLK_ENABLE();
	//LL_GPIO_AF_Remap_SWJ_NOJTAG();
#endif
	return 0;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	if(high) GPIOn->BSRR = msk;
	else GPIOn->BRR = msk;

#if 0
	high = GPIOn->ODR & msk ? 1 : 0;
	return high;
#else
	return 0;
#endif
}

static int gpio_inv_hw(const gpio_t *gpio)
{
	GPIO_TypeDef *GPIOn = gpio_port(gpio->bind);
	int msk = gpio_msk(gpio->bind);
	int high = GPIOn->ODR & msk ? 1 : 0;
	if(high) GPIOn->BRR = msk;
	else GPIOn->BSRR = msk;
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

	switch(gpio->bind[1]) {
	case 'A': __HAL_RCC_GPIOA_CLK_ENABLE(); break;
	case 'B': __HAL_RCC_GPIOB_CLK_ENABLE(); break;
	case 'C': __HAL_RCC_GPIOC_CLK_ENABLE(); break;
	case 'D': __HAL_RCC_GPIOD_CLK_ENABLE(); break;
	//case 'E': __HAL_RCC_GPIOE_CLK_ENABLE(); break;
#if STM32G071xx == 1
	case 'F': __HAL_RCC_GPIOF_CLK_ENABLE(); break;
#endif
	default:
		sys_assert(1 == 0);
	}

	GPIO_InitTypeDef  GPIO_InitStruct;
	GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
	GPIO_InitStruct.Pull  = GPIO_PULLUP;
	GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_MEDIUM;
	GPIO_InitStruct.Pin = msk;
	GPIO_InitStruct.Alternate = gpio->afx;

	switch(gpio->mode) {
	case GPIO_AFPP:
		GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
		GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		break;
	case GPIO_AFIN:
		GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
		GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		break;
	case GPIO_AIN:
	case GPIO_AOUT:
		GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
		GPIO_InitStruct.Pull  = GPIO_NOPULL;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		break;
	case GPIO_DIN:
		GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		break;
	case GPIO_IPU:
		GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
		GPIO_InitStruct.Pull  = GPIO_PULLUP;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		break;
	case GPIO_QPU:
		GPIO_InitStruct.Mode = GPIO_MODE_INPUT | GPIO_MODE_IT_FALLING;
		GPIO_InitStruct.Pull  = GPIO_PULLUP;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		break;
	case GPIO_IPD:
		GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
		GPIO_InitStruct.Pull  = GPIO_PULLDOWN;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		break;
	case GPIO_QPD:
		GPIO_InitStruct.Mode = GPIO_MODE_INPUT | GPIO_MODE_IT_RISING;
		GPIO_InitStruct.Pull  = GPIO_PULLDOWN;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		break;
	case GPIO_PP0:
	case GPIO_PP1:
		GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		if(gpio->mode == GPIO_PP1) gpio_set_hw(gpio, 1 ^ gpio->invt);
		else gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;
	case GPIO_OD0:
	case GPIO_OD1:
		GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_OD;
		HAL_GPIO_Init(GPIOn, &GPIO_InitStruct);
		if(gpio->mode == GPIO_OD1) gpio_set_hw(gpio, 1 ^ gpio->invt);
		else gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;
	default:
		sys_assert(1 == 0); //gpio mode unsupport
	}

	return 0;
}

const gpio_drv_t gpio_def = {
	.name = "stm32g0xx",
	.init = gpio_init_hw,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.inv = gpio_inv_hw,
	.get = gpio_get_hw,
};
