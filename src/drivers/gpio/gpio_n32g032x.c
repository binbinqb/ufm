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
*  miaofng@2022-10-04 port to cm32m101
*  miaofng@2023-10-19 port to n32g032x
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "common/bitops.h"
#include "ulp/gpio.h"

//bind := "PA0" or "PB10"
static GPIO_Module* gpio_port(const char *bind)
{
	GPIO_Module *port_list[] = {
		GPIOA, GPIOB, GPIOC, GPIOD, GPIOF,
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
	RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_AFIO, ENABLE);
	return 0;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	GPIO_Module* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);

	//note: ch32f203c8 GPIOC has hw bug
    if(high) GPIO_SetBits(GPIOx, pin);
	else GPIO_ResetBits(GPIOx, pin);
	return 0;
}

static int gpio_inv_hw(const gpio_t *gpio)
{
	GPIO_Module* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);
	GPIOx->POD ^= pin;
	return 0;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	GPIO_Module* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);
	//note: ch32f203c8 GPIOC has hw bug
	return GPIO_ReadInputDataBit(GPIOx, pin) ? 1 : 0;
}

static int gpio_config_hw(const gpio_t *gpio)
{
	sys_assert(gpio != NULL);
	GPIO_Module* GPIOx = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);

	switch(gpio->bind[1]) {
	case 'A': RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA, ENABLE); break;
	case 'B': RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOB, ENABLE); break;
	case 'C': RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOC, ENABLE); break;
	case 'D': RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOD, ENABLE); break;
	case 'F': RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOF, ENABLE); break;
	default:
		sys_assert(1 == 0);
	}

	GPIO_InitType iocfg;
	GPIO_InitStruct(&iocfg);
	iocfg.Pin = gpio_msk(gpio->bind);
	iocfg.GPIO_Pull = GPIO_NO_PULL;
	iocfg.GPIO_Current = GPIO_DC_LOW;
	iocfg.GPIO_Alternate = GPIO_NO_AF;

	uint8_t GPIO_PortSourceX = gpio->bind[1] - 'A';
	uint8_t GPIO_PinSourceX  = gpio_pin(gpio->bind);
	uint32_t EXTI_LineX      = gpio_msk(gpio->bind);

	EXTI_InitType EXTI_InitStructure = {0};
	EXTI_InitStructure.EXTI_Line = EXTI_LineX;
	EXTI_InitStructure.EXTI_Mode = EXTI_Mode_Interrupt;
	EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Falling;
	EXTI_InitStructure.EXTI_LineCmd = ENABLE;

	int olvl = -1;
	switch(gpio->mode) {
	case GPIO_AIN:
	case GPIO_AOUT:
		iocfg.GPIO_Mode = GPIO_MODE_ANALOG;
		break;
	case GPIO_DIN:
		iocfg.GPIO_Mode = GPIO_MODE_INPUT;
		break;
	case GPIO_IPU:
	case GPIO_QPU:
		iocfg.GPIO_Mode = GPIO_MODE_INPUT;
		iocfg.GPIO_Pull = GPIO_PULL_UP;
		if(gpio->mode == GPIO_QPU) { //fall going trig
			GPIO_ConfigEXTILine(GPIO_PortSourceX, GPIO_PinSourceX);
			EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Falling;
			EXTI_InitPeripheral(&EXTI_InitStructure);
		}
		break;

	case GPIO_IPD:
	case GPIO_QPD:
		iocfg.GPIO_Mode = GPIO_MODE_INPUT;
		iocfg.GPIO_Pull = GPIO_PULL_DOWN;
		if(gpio->mode == GPIO_QPD) { //upgoing trig
			GPIO_ConfigEXTILine(GPIO_PortSourceX, GPIO_PinSourceX);
			EXTI_InitStructure.EXTI_Trigger = EXTI_Trigger_Rising ;
			EXTI_InitPeripheral(&EXTI_InitStructure);
		}
		break;

	case GPIO_PP0:
	case GPIO_PP1:
		iocfg.GPIO_Current = GPIO_DC_HIGH;
		iocfg.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
		olvl = (gpio->mode == GPIO_PP1) ? 1 : 0;
		break;

	case GPIO_OD0:
	case GPIO_OD1:
		iocfg.GPIO_Mode = GPIO_MODE_OUTPUT_OD;
		olvl = (gpio->mode == GPIO_OD1) ? 1 : 0;
		break;

	case GPIO_AFIN:
		iocfg.GPIO_Mode = GPIO_MODE_AF_PP;
		iocfg.GPIO_Pull = GPIO_PULL_UP;
		iocfg.GPIO_Alternate = gpio->afx;
		break;
	case GPIO_AFPP:
		iocfg.GPIO_Mode = GPIO_MODE_AF_PP;
		iocfg.GPIO_Alternate = gpio->afx;
		break;
	case GPIO_AFOD:
		iocfg.GPIO_Mode = GPIO_MODE_AF_OD;
		iocfg.GPIO_Alternate = gpio->afx;
		break;

	default:
		sys_assert(1 == 0); //gpio mode unsupport
	}

	GPIO_InitPeripheral(GPIOx, &iocfg);
	if(olvl >= 0) gpio_set_hw(gpio, olvl ^ gpio->invt);
	return 0;
}

const gpio_drv_t gpio_def = {
#if CONFIG_CPU_N32G032X == 1
	.name = "N32G032X",
#else
	.name = "CM32M101A",
#endif
	.init = gpio_init_hw,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.inv = gpio_inv_hw,
	.get = gpio_get_hw,
};
