#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/adc.h"
#include "ulp/can.h"
#include "board_cfg.h"

#if CONFIG_DRIVER_GPIO != 1
#error "CVM0146 EVB requires CONFIG_DRIVER_GPIO"
#endif

/* CVA-CVM014x-EVK-003 v2.0, tables 1 and 3. Logical zero leaves LEDs off. */
GPIO_DECLARE_INV(GPIO_PP0, PD01, LED_R)
GPIO_DECLARE_INV(GPIO_PP0, PD03, LED_G)
GPIO_DECLARE_INV(GPIO_PP0, PA17, LED_B)
GPIO_DECLARE_INV(GPIO_DIN, PA12, S2)
GPIO_DECLARE_INV(GPIO_DIN, PA13, S3)
GPIO_DECLARE_INV(GPIO_DIN, PA14, S4)

#if CONFIG_DRIVER_UART2 == 1
GPIO_DECLARE_AF3(GPIO_AFIN, PD17, UART2_RX)
GPIO_DECLARE_AF3(GPIO_AFPP, PE12, UART2_TX)
#endif

/* CAN transceivers TJA1044GT/3: STB 0 = active, 1 = standby */
#if CONFIG_DRIVER_CAN0 == 1
GPIO_DECLARE_AF5(GPIO_AFIN, PE04, CAN0_RX)
GPIO_DECLARE_AF5(GPIO_AFPP, PE05, CAN0_TX)
GPIO_DECLARE(GPIO_PP0, PC01, CAN0_STB)
#endif

#if CONFIG_DRIVER_CAN1 == 1
GPIO_DECLARE_AF3(GPIO_AFIN, PC06, CAN1_RX)
GPIO_DECLARE_AF3(GPIO_AFPP, PC07, CAN1_TX)
GPIO_DECLARE(GPIO_PP0, PE13, CAN1_STB)
#endif

#if CONFIG_DRIVER_CAN2 == 1
GPIO_DECLARE_AF3(GPIO_AFIN, PE25, CAN2_RX)
GPIO_DECLARE_AF3(GPIO_AFPP, PE24, CAN2_TX)
GPIO_DECLARE(GPIO_PP0, PE23, CAN2_STB)
#endif

#if CONFIG_DRIVER_CAN3 == 1
GPIO_DECLARE_AF3(GPIO_AFIN, PA10, CAN3_RX)
GPIO_DECLARE_AF3(GPIO_AFPP, PA11, CAN3_TX)
GPIO_DECLARE(GPIO_PP0, PE00, CAN3_STB)
#endif

/* EVB EEPROM (AT24C128): PTA2=SDA, PTA3=SCL, PTE14=WP (0=write enable) */
#if CONFIG_DRIVER_ADC0 == 1
GPIO_DECLARE(GPIO_AIN, PC15, I_AN_VBAT)
GPIO_DECLARE(GPIO_AIN, PC14, AN_POT_1)

static const adc_ch_t adc0_channels[] = {
	{ .ainx = AIN13, .gain = 1.0f / 0.23f, .name = "I_AN_VBAT" },
	{ .ainx = AIN12, .gain = 1.0f, .name = "AN_POT_1" },
};
static const adc_cfg_t adc0_cfg = {
	.vref = EVB_ADC_VREF, .gain = 1,
	.nr_of_ch = sizeof(adc0_channels) / sizeof(adc0_channels[0]),
	.ch_list = adc0_channels,
};
#endif

#if CONFIG_DRIVER_ADC1 == 1
GPIO_DECLARE(GPIO_AIN, PD02, AN_POT_2)

static const adc_ch_t adc1_channels[] = {
	{ .ainx = AIN02, .gain = 1.0f, .name = "AN_POT_2" },
};
static const adc_cfg_t adc1_cfg = {
	.vref = EVB_ADC_VREF,
	.nr_of_ch = sizeof(adc1_channels) / sizeof(adc1_channels[0]),
	.ch_list = adc1_channels,
};
#endif

#if CONFIG_DRIVER_ADC0 == 1
int board_adc0_init(void)
{
	return adc0.init(&adc0_cfg);
}
#endif

#if CONFIG_DRIVER_ADC1 == 1
int board_adc1_init(void)
{
	return adc1.init(&adc1_cfg);
}
#endif

#if CONFIG_DRIVER_CAN0 == 1 || CONFIG_DRIVER_CAN1 == 1 || CONFIG_DRIVER_CAN2 == 1 || CONFIG_DRIVER_CAN3 == 1
/* 下标为物理通道，仅已启用的通道有意义。保留原有汇总返回值。 */
static volatile int can_init_status[4];
#endif

int evb_can_init(void)
{
#if (CONFIG_DRIVER_CAN0 == 1) || (CONFIG_DRIVER_CAN1 == 1) || (CONFIG_DRIVER_CAN2 == 1) || (CONFIG_DRIVER_CAN3 == 1)
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = 500000;
	can_status_t status;
	int result = 0;
#if CONFIG_DRIVER_CAN0 == 1
	gpio_set_fast(CAN0_STB, 0);
	can0.init(&cfg);
	can_init_status[0] = can0.status(&status);
	result |= can_init_status[0];
#endif
#if CONFIG_DRIVER_CAN1 == 1
	gpio_set_fast(CAN1_STB, 0);
	can1.init(&cfg);
	can_init_status[1] = can1.status(&status);
	result |= can_init_status[1];
#endif
#if CONFIG_DRIVER_CAN2 == 1
	gpio_set_fast(CAN2_STB, 0);
	can2.init(&cfg);
	can_init_status[2] = can2.status(&status);
	result |= can_init_status[2];
#endif
#if CONFIG_DRIVER_CAN3 == 1
	gpio_set_fast(CAN3_STB, 0);
	can3.init(&cfg);
	can_init_status[3] = can3.status(&status);
	result |= can_init_status[3];
#endif
	return result;
#else
	return 0;
#endif
}
