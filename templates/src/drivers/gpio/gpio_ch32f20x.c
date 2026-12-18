/*
*
*  miaofng@2016-09-12 routine for usbhub ctrl board v2.x
*  miaofng@2017-07-15 remove hash algo
*  miaofng@2019-01-17 port to stm8
*  miaofng@2019-04-29 port to stm32l431
*  miaofng@2021-01-12 port to hc32f030
*  miaofng@2021-12-07 port to hc32f460
*  miaofng@2022-05-12 port to ch579
*  miaofng@2022-06-19 port to ch32f207
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "common/bitops.h"
#include "ulp/gpio.h"
#include "ch32f20x.h"
#include "ch32f20x_gpio.h"
#include "ch32f20x_exti.h"
#include "ch32f20x_rcc.h"
#include "ulp/gpio.h"

//bind := "PA0" or "PB10"
static GPIO_TypeDef* gpio_port(const char *bind)
{
	GPIO_TypeDef *port_list[] = {
		GPIOA, GPIOB, GPIOC, GPIOD,
		GPIOE, GPIOF, GPIOG
	};

	char port = bind[1];
	sys_assert((port >= 'A') && (port <= 'G'));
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
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
	return 0;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	GPIO_TypeDef* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);

	//note: ch32f203c8 GPIOC has hw bug
    if(high) GPIO_SetBits(GPIOx, pin);
	else GPIO_ResetBits(GPIOx, pin);
	return 0;
}

static int gpio_inv_hw(const gpio_t *gpio)
{
	GPIO_TypeDef* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);
	GPIOx->OUTDR ^= pin;
	return 0;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	GPIO_TypeDef* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);
	//note: ch32f203c8 GPIOC has hw bug
	return GPIO_ReadInputDataBit(GPIOx, pin) ? 1 : 0;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	sys_assert(gpio != NULL);
	GPIO_TypeDef* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);

	switch(gpio->bind[1]) {
	case 'A': RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE); break;
	case 'B': RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE); break;
	case 'C': RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE); break;
	case 'D': RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD, ENABLE); break;
	case 'E': RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE, ENABLE); break;
	default:
		sys_assert(1 == 0);
	}

	GPIO_InitTypeDef iocfg;
	GPIO_StructInit(&iocfg);
	iocfg.GPIO_Pin = gpio_msk(gpio->bind);


	uint8_t GPIO_PortSourceX = gpio->bind[1] - 'A';
	uint8_t GPIO_PinSourceX  = gpio_pin(gpio->bind);
	uint32_t EXTI_LineX      = gpio_msk(gpio->bind);

	EXTI_InitTypeDef EXTI_InitStructure = {0};
	EXTI_InitStructure.EXTI_Line = EXTI_LineX;
	EXTI_InitStructure.EXTI_Mode = EXTI_Mode_Interrupt;
	EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Falling;
	EXTI_InitStructure.EXTI_LineCmd = ENABLE;

	int olvl = -1;
	switch(gpio->mode) {
	case GPIO_AIN:
	case GPIO_AOUT:
		iocfg.GPIO_Mode = GPIO_Mode_AIN;
		break;
	case GPIO_DIN:
		iocfg.GPIO_Mode = GPIO_Mode_IN_FLOATING;
		break;
	case GPIO_IPU:
	case GPIO_QPU:
		iocfg.GPIO_Mode = GPIO_Mode_IPU;
		if(gpio->mode == GPIO_QPU) { //fall going trig
			GPIO_EXTILineConfig(GPIO_PortSourceX, GPIO_PinSourceX);
			EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Falling;
			EXTI_Init(&EXTI_InitStructure);
		}
		break;

	case GPIO_IPD:
	case GPIO_QPD:
		iocfg.GPIO_Mode = GPIO_Mode_IPD;
		if(gpio->mode == GPIO_QPD) { //upgoing trig
			GPIO_EXTILineConfig(GPIO_PortSourceX, GPIO_PinSourceX);
			EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Rising ;
			EXTI_Init(&EXTI_InitStructure);
		}
		break;

	case GPIO_PP0:
	case GPIO_PP1:
		iocfg.GPIO_Mode = GPIO_Mode_Out_PP;
		olvl = (gpio->mode == GPIO_PP1) ? 1 : 0;
		break;

	case GPIO_OD0:
	case GPIO_OD1:
		iocfg.GPIO_Mode = GPIO_Mode_Out_OD;
		olvl = (gpio->mode == GPIO_OD1) ? 1 : 0;
		break;

	case GPIO_AFIN:
		iocfg.GPIO_Mode = GPIO_Mode_IPU;
		break;
	case GPIO_AFPP:
		iocfg.GPIO_Mode = GPIO_Mode_AF_PP;
		iocfg.GPIO_Speed = GPIO_Speed_50MHz;
		break;
	case GPIO_AFOD:
		iocfg.GPIO_Mode = GPIO_Mode_AF_OD;
		iocfg.GPIO_Speed = GPIO_Speed_10MHz;
		break;

	default:
		sys_assert(1 == 0); //gpio mode unsupport
	}

	GPIO_Init(GPIOx, &iocfg);
	if(olvl >= 0) gpio_set_hw(gpio, olvl ^ gpio->invt);
	return 0;
}

const gpio_drv_t gpio_def = {
	.name = "CH32F20X",
	.init = gpio_init_hw,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.inv = gpio_inv_hw,
	.get = gpio_get_hw,
};
