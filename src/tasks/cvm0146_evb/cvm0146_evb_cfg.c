#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/adc.h"
#include "ulp/can.h"
#include "ulp/i2c.h"
#include "ulp/spi.h"
#include "ulp/pwm.h"
#include "cvm0146_evb_cfg.h"

#if CONFIG_CANIF == 1 && CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
#include "rcm_reg.h"
#include "dbc_generated_can1.h"

uint32_t evb_reset_reason(void)
{
	const uint32_t flags = cvm_mcu.resetDrv.rcmReg->RST_FLAG;

	/* V2.5 section 25.3.3: POR clears on other resets; its reset image includes LVR and PIN.
	 * External PIN alone can retain older WDG, LVR or flash flags; do not prioritize a bit. */
	switch (flags) {
	case RCM_RST_FLAG_POR_RST_MASK:
	case RCM_RST_FLAG_POR_RST_MASK | RCM_RST_FLAG_LVR_RST_MASK | RCM_RST_FLAG_PIN_RST_MASK:
		return DBC_GENERATED_CAN1_EVB_UPTIME_RESET_REASON_POWER_ON_CHOICE;
	case RCM_RST_FLAG_WDG_RST_MASK:
		return DBC_GENERATED_CAN1_EVB_UPTIME_RESET_REASON_WATCHDOG_CHOICE;
	case RCM_RST_FLAG_SYS_RST_MASK:
		return DBC_GENERATED_CAN1_EVB_UPTIME_RESET_REASON_SOFTWARE_CHOICE;
	case RCM_RST_FLAG_LVR_RST_MASK:
		return DBC_GENERATED_CAN1_EVB_UPTIME_RESET_REASON_BROWN_OUT_CHOICE;
	case RCM_RST_FLAG_MDMAP_RST_MASK:
		return DBC_GENERATED_CAN1_EVB_UPTIME_RESET_REASON_DEBUG_CHOICE;
	default:
		return DBC_GENERATED_CAN1_EVB_UPTIME_RESET_REASON_INVALID_CHOICE;
	}
}
#endif

#if CONFIG_DRIVER_I2C0 == 1
GPIO_DECLARE_AF3(GPIO_AFOD, PA02, I2C0_SDA)
GPIO_DECLARE_AF3(GPIO_AFOD, PA03, I2C0_SCL)
GPIO_DECLARE(GPIO_PP1, PE14, EEPROM_WP)
#endif

int evb_adc_init(void)
{
	int status = 0;
#if CONFIG_DRIVER_ADC0 == 1
	status = board_adc0_init();
#endif
#if CONFIG_DRIVER_ADC1 == 1
	/* 两路独立启动，返回首个错误，不能按位合并负错误码。 */
	int adc1_status = board_adc1_init();
	if (status == 0) {
		status = adc1_status;
	}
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
