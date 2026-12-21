#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/adc.h"
#include "ulp/can.h"
#include "ulp/i2c.h"
#include "ulp/spi.h"
#include "ulp/pwm.h"
#include "cvm0146_evb_cfg.h"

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
#if CONFIG_DRIVER_I2C0 == 1
GPIO_DECLARE_AF3(GPIO_AFOD, PA02, I2C0_SDA)
GPIO_DECLARE_AF3(GPIO_AFOD, PA03, I2C0_SCL)
GPIO_DECLARE(GPIO_PP1, PE14, EEPROM_WP)
#endif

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

int evb_adc_init(void)
{
	int status = 0;
#if CONFIG_DRIVER_ADC0 == 1
	status |= adc0.init(&adc0_cfg);
#endif
#if CONFIG_DRIVER_ADC1 == 1
	status |= adc1.init(&adc1_cfg);
#endif
#if CONFIG_LIB_SHELL == 1 && CONFIG_ADC_CMD == 1
#if CONFIG_DRIVER_ADC0 == 1
	adc_cmd = &adc0;
#elif CONFIG_DRIVER_ADC1 == 1
	adc_cmd = &adc1;
#endif
#endif
	return status;
}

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
	result |= can0.status(&status);
#endif
#if CONFIG_DRIVER_CAN1 == 1
	gpio_set_fast(CAN1_STB, 0);
	can1.init(&cfg);
	result |= can1.status(&status);
#endif
#if CONFIG_DRIVER_CAN2 == 1
	gpio_set_fast(CAN2_STB, 0);
	can2.init(&cfg);
	result |= can2.status(&status);
#endif
#if CONFIG_DRIVER_CAN3 == 1
	gpio_set_fast(CAN3_STB, 0);
	can3.init(&cfg);
	result |= can3.status(&status);
#endif
	return result;
#else
	return 0;
#endif
}

int evb_i2c_init(void)
{
#if CONFIG_DRIVER_I2C0 == 1
	gpio_set_fast(EEPROM_WP, 1);
	return i2c0.init(100000);
#else
	return 0;
#endif
}

#if CONFIG_DRIVER_SPI1 == 1
GPIO_DECLARE_AF3(GPIO_AFPP, PB14, SPI1_SCK)
GPIO_DECLARE_AF3(GPIO_AFIN, PB15, SPI1_SDI)
GPIO_DECLARE_AF3(GPIO_AFPP, PB16, SPI1_SDO)
GPIO_DECLARE(GPIO_PP1, PB17, LIS3_CS)

static int lis_transfer(unsigned cmd, uint8_t *buf, unsigned len)
{
	gpio_set_fast(LIS3_CS, 0);
	int r = spi1.send(cmd);
	for (unsigned i = 0; r >= 0 && i < len; ++i) {
		/* 读寄存器时发送空字节，靠时钟把数据移回来。 */
		if (cmd & 0x80)
			r = spi1.send(0);
		else
			r = spi1.send(buf[i]);
		if (r >= 0 && (cmd & 0x80))
			buf[i] = r;
	}
	gpio_set_fast(LIS3_CS, 1);
	if (r < 0)
		return -1;
	return 0;
}

static int lis_init(void)
{
	const spi_cfg_t cfg = {.freq = 1000000, .bits = 8, .cpol = 1, .cpha = 1, .bseq = 1};
	uint8_t id = 0, ctrl1 = 0x57, ctrl4 = 0x88; /* 100 Hz, XYZ, BDU, HR, +/-2 g */
	spi1.init(&cfg);
	if (lis_transfer(0x8f, &id, 1) || id != 0x33)
		return -1;
	return lis_transfer(0x23, &ctrl4, 1) || lis_transfer(0x20, &ctrl1, 1);
}

#if CONFIG_LIB_SHELL == 1 && CONFIG_EVB_LIS_CMD == 1
int evb_lis_read_xyz(uint8_t *id, int xyz[3])
{
	uint8_t data[6];
	*id = 0;
	if (lis_transfer(0x8f, id, 1) || *id != 0x33 || lis_transfer(0xe8, data, 6))
		return -1;

	for (int i = 0; i < 3; ++i)
		xyz[i] = (int16_t)(data[2*i] | (data[2*i+1] << 8)) / 16;
	return 0;
}
#endif
#endif

#if CONFIG_DRIVER_PWM2 == 1
GPIO_DECLARE_AF4(GPIO_AFPP, PD00, RGB_RED)
GPIO_DECLARE_AF4(GPIO_AFPP, PE15, RGB_GREEN)
GPIO_DECLARE_AF4(GPIO_AFPP, PE16, RGB_BLUE)

#endif

void evb_peripherals_init(void)
{
#if CONFIG_DRIVER_SPI1 == 1
	if (lis_init())
		printf("LIS3DH init failed\n");
#endif
#if CONFIG_DRIVER_PWM2 == 1
	const pwm_cfg_t cfg = {.hz = 1000, .fs = 100};
	if (pwm2.init(&cfg))
		printf("MFT2 init failed\n");
#endif
}
