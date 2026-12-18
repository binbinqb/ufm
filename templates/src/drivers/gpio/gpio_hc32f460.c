/*
*
*  miaofng@2016-09-12 routine for usbhub ctrl board v2.x
*  miaofng@2017-07-15 remove hash algo
*  miaofng@2019-01-17 port to stm8
*  miaofng@2019-04-29 port to stm32l431
*  miaofng@2021-01-12 port to hc32f030
*  miaofng@2021-12-07 port to hc32f460
*/

#include "ulp/sys.h"
#include <string.h>
#include <ctype.h>
#include "common/bitops.h"
#include "ulp/gpio.h"
#include "hc32f460_gpio.h"
#include "ulp/gpio.h"

//bind := "PA0" or "PB10"
static en_port_t gpio_port(const char *bind)
{
	int port_list[] = {
		PortA,
		PortB,
		PortC,
		PortD,
		PortE,
		-1, /*F*/
		-1, /*G*/
		PortH,
	};

	char port_name = bind[1];
	sys_assert((port_name >= 'A') && (port_name <= 'H'));
	int port = port_list[port_name - 'A'];
	sys_assert(port >= 0);
	return (en_port_t)(port);
}

//bind := "PA0" or "PB10"
static int gpio_pin(const char *bind)
{
	return atoi(&bind[2]);
}

//bind := "PA0" or "PB10"
static int gpio_msk(const char *bind)
{
	int pin = gpio_pin(bind);
	int mask = 1 << pin;
	return mask;
}

static int gpio_init_hw(void)
{
#if CONFIG_GPIO_JTAG == 1
	uint8_t debug_pins = TDO_SWO | TDI | TRST;
	PORT_DebugPortSetting(debug_pins, Disable);
#endif
	return 0;
}

static int gpio_set_hw(const gpio_t *gpio, int high)
{
	en_port_t port = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);
	if(high) PORT_SetBits(port, pin);
	else PORT_ResetBits(port, pin);
	return 0;
}

static int gpio_inv_hw(const gpio_t *gpio)
{
	en_port_t port = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);
	PORT_Toggle(port, pin);
	return 0;
}

static int gpio_get_hw(const gpio_t *gpio)
{
	en_port_t port = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);
	return PORT_GetBit(port, (en_pin_t)pin);
}

static int gpio_config_hw(const gpio_t *gpio)
{
	sys_assert(gpio != NULL);
	en_port_t port = gpio_port(gpio->bind);
	int pin = gpio_msk(gpio->bind);

	stc_port_init_t stcPortInit;
	MEM_ZERO_STRUCT(stcPortInit);
	stcPortInit.enPinMode = Pin_Mode_In;
	stcPortInit.enExInt = Disable;
	stcPortInit.enPullUp = Enable;

	switch(gpio->mode) {
	case GPIO_AIN:
		stcPortInit.enPinMode = Pin_Mode_Ana;
		stcPortInit.enPullUp = Disable;
		break;
	case GPIO_DIN:
		stcPortInit.enPinMode = Pin_Mode_In;
		stcPortInit.enPullUp = Disable;
		break;
	case GPIO_IPU:
	case GPIO_QPU:
		stcPortInit.enPinMode = Pin_Mode_In;
		stcPortInit.enPullUp = Enable;
		if(gpio->mode == GPIO_QPU) { //fall going trig
			 stcPortInit.enExInt = Enable;
		}
		break;

#if 0 //hc32f460 do not support IPD/QPD
	case GPIO_IPD:
	case GPIO_QPD:
		_SET(GPIOn->DIR);
		_SET(GPIOn->PD);
		if(gpio->mode == GPIO_QPD) { //upgoing trig
			_SET(GPIOn->RIE);
		}
		break;
#endif

	case GPIO_PP0:
	case GPIO_PP1:
		stcPortInit.enPinMode = Pin_Mode_Out;
		stcPortInit.enPinDrv = Pin_Drv_H; //0.4Vdrop@8mA, 1.3Vdrop@20mA
		stcPortInit.enPinOType = Pin_OType_Cmos;
		if(gpio->mode == GPIO_PP1) gpio_set_hw(gpio, 1 ^ gpio->invt);
		else gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;
	case GPIO_OD0:
	case GPIO_OD1:
		stcPortInit.enPinMode = Pin_Mode_Out;
		stcPortInit.enPinDrv = Pin_Drv_H; //0.4Vdrop@8mA, 1.3Vdrop@20mA
		stcPortInit.enPinOType = Pin_OType_Od;
		if(gpio->mode == GPIO_OD1) gpio_set_hw(gpio, 1 ^ gpio->invt);
		else gpio_set_hw(gpio, 0 ^ gpio->invt);
		break;

	case GPIO_AFIN:
	case GPIO_AFPP:
		break;
	default:
		sys_assert(1 == 0); //gpio mode unsupport
	}

	PORT_Init(port, pin, &stcPortInit);
	PORT_SetFunc(port, pin, (en_port_func_t) gpio->afx, Disable);
	return 0;
}

const gpio_drv_t gpio_def = {
	.name = "hc32f460",
	.init = gpio_init_hw,
	.config = gpio_config_hw,
	.set = gpio_set_hw,
	.inv = gpio_inv_hw,
	.get = gpio_get_hw,
};
