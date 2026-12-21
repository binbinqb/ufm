#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/adc.h"
#include "ulp/can.h"
#include "ulp/i2c.h"
#include "ulp/led.h"
#include "ulp/spi.h"
#include "ulp/pwm.h"
#if CONFIG_LIB_SHELL == 1
#include "shell/cmd.h"
#endif
#include <string.h>
#include <stdlib.h>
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

/* VREFH follows VDDA. Use 3.3f when the board supply jumper is set to 3V3. */
#define EVB_ADC_VREF 5.0f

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

unsigned evb_buttons(void)
{
	unsigned pressed = 0;
	if (gpio_get_fast(S2))
		pressed |= EVB_S2;
	if (gpio_get_fast(S3))
		pressed |= EVB_S3;
	if (gpio_get_fast(S4))
		pressed |= EVB_S4;
	return pressed;
}

void led_hwSetStatus(led_t led, led_status_t status)
{
	switch (led) {
	case LED_R: gpio_set_fast(LED_R, status); break;
	case LED_G: gpio_set_fast(LED_G, status); break;
	case LED_B: gpio_set_fast(LED_B, status); break;
	default: break;
	}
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
		r = spi1.send((cmd & 0x80) ? 0 : buf[i]);
		if (r >= 0 && (cmd & 0x80))
			buf[i] = r;
	}
	gpio_set_fast(LIS3_CS, 1);
	return r < 0 ? -1 : 0;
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
static int lis_cmd(int argc, char **argv)
{
	uint8_t id = 0, data[6];
	if (lis_transfer(0x8f, &id, 1) || id != 0x33 || lis_transfer(0xe8, data, 6)) {
		printf("<-1, LIS3DH id=0x%02X\n", id);
		return -1;
	}
	int xyz[3];
	for (int i = 0; i < 3; ++i)
		xyz[i] = (int16_t)(data[2*i] | (data[2*i+1] << 8)) / 16;
	printf("<+0, WHO_AM_I=0x%02X x=%d y=%d z=%d mg\n", id, xyz[0], xyz[1], xyz[2]);
	return 0;
}
DECLARE_CMD(entry_lis_cmd) = {"LIS", lis_cmd, "LIS3DH XYZ in mg"};
#endif
#endif

#if CONFIG_DRIVER_PWM2 == 1
GPIO_DECLARE_AF4(GPIO_AFPP, PD00, RGB_RED)
GPIO_DECLARE_AF4(GPIO_AFPP, PE15, RGB_GREEN)
GPIO_DECLARE_AF4(GPIO_AFPP, PE16, RGB_BLUE)

#if CONFIG_LIB_SHELL == 1 && CONFIG_EVB_RGB_CMD == 1
static int rgb_cmd(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "sample")) {
		/* CHOV reflects the final output level in peripheral mode. */
		MftRegType *timer = cvm_mcu.mftDrv2.reg;
		unsigned high[3] = {0}, samples = 0, rising = 0, previous = 0;
		time_t deadline = time_get(50);
		do {
			unsigned bits = MftReg_GetCscChov(timer, 0) |
				(MftReg_GetCscChov(timer, 6) << 1) | (MftReg_GetCscChov(timer, 7) << 2);
			for (unsigned i = 0; i < 3; ++i) {
				high[i] += (bits >> i) & 1;
				if (samples && ((bits & ~previous) & (1u << i)))
					++rising;
			}
			previous = bits;
			++samples;
		} while (time_left(deadline) > 0);
		printf("RGB MFT high (permille) %u %u %u, rising edges total=%u/50ms\n",
			high[0]*1000/samples, high[1]*1000/samples, high[2]*1000/samples, rising);
		return 0;
	}
	if (argc == 4) {
#if CONFIG_CANIF == 1 && CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
		printf("RGB output is controlled by the EVB dimmer; use RGB sample to observe it\n");
		return -1;
#else
		int v[3];
		for (int i = 0; i < 3; ++i) {
			char *end;
			long n = strtol(argv[i+1], &end, 10);
			if (end == argv[i+1] || *end || n < 0 || n > 100)
				return -1;
			v[i] = n;
		}
		if (pwm20.set(v[0]) || pwm26.set(v[1]) || pwm27.set(v[2]))
			return -1;
#endif
	} else if (argc != 1)
		return -1;
	MftRegType *m = cvm_mcu.mftDrv2.reg;
	printf("MFT2 CNT=%u MOD=%u C0=%u C6=%u C7=%u\n", MftReg_GetCntCount(m),
		MftReg_GetModuloMod(m), MftReg_GetCvVal(m, 0), MftReg_GetCvVal(m, 6), MftReg_GetCvVal(m, 7));
	return 0;
}
DECLARE_CMD(entry_rgb_cmd) = {"RGB", rgb_cmd, "RGB [red green blue] 0..100 percent, RGB sample"};
#endif
#endif

#if CONFIG_DRIVER_I2C0 == 1 && CONFIG_LIB_SHELL == 1 && CONFIG_EVB_EEPROM_CMD == 1
#define AT24_ADDR 0xa0
#define TEST_ADDR 0x3ff8

static int ee_write(const uint8_t *data)
{
	gpio_set_fast(EEPROM_WP, 0);
	int rc = i2c0.wbuf(AT24_ADDR, TEST_ADDR, 2, data, 8);
	gpio_set_fast(EEPROM_WP, 1);
	mdelay(10);
	return rc;
}

static int ee_cmd(int argc, char **argv)
{
	uint8_t old[8], check[8], pattern[8];
	if (i2c0.rbuf(AT24_ADDR, TEST_ADDR, 2, old, 8)) {
		printf("<-1, AT24 read failed\n");
		return -1;
	}
	printf("AT24 3FF8=");
	for (int i = 0; i < 8; ++i) {
		printf("%02X", old[i]);
		pattern[i] = ~old[i];
	}
	printf("\n");
	if (argc == 1)
		return 0;
	if (argc != 2 || strcmp(argv[1], "test") ||
	    i2c0.rbuf(AT24_ADDR, TEST_ADDR, 2, check, 8) || memcmp(check, old, 8))
		return -1;
	int failed = ee_write(pattern) || i2c0.rbuf(AT24_ADDR, TEST_ADDR, 2, check, 8) ||
		memcmp(check, pattern, 8);
	int restored = 0;
	for (int i = 0; !restored && i < 3; ++i)
		restored = !ee_write(old) && !i2c0.rbuf(AT24_ADDR, TEST_ADDR, 2, check, 8) &&
			!memcmp(check, old, 8);
	printf("verify=%d restored=%d\n", !failed, restored);
	return failed || !restored ? -1 : 0;
}
DECLARE_CMD(entry_ee_cmd) = {"EEPROM", ee_cmd, "AT24C128 [test] save/write/verify/restore last 8 bytes"};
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

#if CONFIG_CANIF == 1 && CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
#include "app_signals.h"
#if CONFIG_DRIVER_PWM2 == 1
#include "bcm_lamp.h"

static void evb_rgb_red_run(uint32_t now_ms, bool pot_valid, uint32_t pot_permille)
{
    static bcm_lamp_t local_selector;
    static int applied = -1;
    const bool local = bcm_lamp_step(&local_selector, now_ms, gpio_get_fast(S3), false);
    app_tester_authority_t authority;
    app_rgb_request_mode_t mode;
    float remote_pct = 0.0f;
    const bool remote_valid = app_signal_read_tester_authority(&authority, NULL)
        && authority == APP_TESTER_AUTHORITY_TESTER
        && app_signal_read_rgb_request_mode(&mode, NULL)
        && mode == APP_RGB_REQUEST_MODE_MANUAL
        && app_signal_read_rgb_request_red_pct(&remote_pct, NULL);
    const uint8_t duty = bcm_lamp_duty_pct(local, pot_valid, pot_permille,
                                          remote_valid, remote_pct);

    app_signal_write_button_s3_pressed(local ? APP_BUTTON_S3_PRESSED_PRESSED
                                             : APP_BUTTON_S3_PRESSED_RELEASED);
    if (duty != applied)
    {
        if (pwm20.set(duty) != 0)
        {
            (void)pwm20.set(0);
            applied = -1;
            app_signal_write_led_rgb_mode(APP_LED_RGB_MODE_INVALID);
            app_signal_write_led_rgb_red_pct(0.0f);
            return;
        }
        applied = duty;
    }

    /* Report the duty accepted by the driver, not an optical measurement. */
    app_signal_write_led_rgb_red_pct(duty);
    app_signal_write_led_rgb_mode(duty ? APP_LED_RGB_MODE_MANUAL : APP_LED_RGB_MODE_OFF);
}
#endif

/* EVB surrogate loads. Sense the logical pin level after driving it.
 * No CS sensor is connected to these LEDs. */
void rte_io_run(uint32_t now_ms, bool s2_pressed, evb_load_outputs_t outputs)
{

	static uint32_t last_sample;
	gpio_set_fast(LED_R, outputs.load0);
	gpio_set_fast(LED_G, outputs.load1);
	gpio_set_fast(LED_B, outputs.load2);

	/* 状态报文使用引脚回读值，不能直接用控制请求代替。 */
	if (gpio_get_fast(LED_R)) {
		app_signal_write_load0_state(APP_LOAD0_STATE_ON);
		app_signal_write_load0_duty_pct(100);
	} else {
		app_signal_write_load0_state(APP_LOAD0_STATE_OFF);
		app_signal_write_load0_duty_pct(0);
	}
	if (gpio_get_fast(LED_G)) {
		app_signal_write_load1_state(APP_LOAD1_STATE_ON);
		app_signal_write_load1_duty_pct(100);
	} else {
		app_signal_write_load1_state(APP_LOAD1_STATE_OFF);
		app_signal_write_load1_duty_pct(0);
	}
	if (gpio_get_fast(LED_B)) {
		app_signal_write_load2_state(APP_LOAD2_STATE_ON);
		app_signal_write_load2_duty_pct(100);
	} else {
		app_signal_write_load2_state(APP_LOAD2_STATE_OFF);
		app_signal_write_load2_duty_pct(0);
	}
	app_signal_write_current_validity(APP_CURRENT_VALIDITY_NOSENSOR);
	app_signal_write_state_counter(now_ms / 20u & 255u);
	if (now_ms - last_sample < 10u)
		return;
	last_sample = now_ms;
	if (s2_pressed)
		app_signal_write_button_s2_pressed(APP_BUTTON_S2_PRESSED_PRESSED);
	else
		app_signal_write_button_s2_pressed(APP_BUTTON_S2_PRESSED_RELEASED);
	app_signal_write_uptime_ms(now_ms);
	app_signal_write_evb_alive_counter(now_ms / 1000u & 15u);
	app_signal_write_com_ready(APP_COM_READY_VALID);
	app_signal_write_operating_mode(APP_OPERATING_MODE_NORMAL);
    bool pot1_valid = false;
    uint32_t pot1_permille = 0;
#if CONFIG_DRIVER_ADC0 == 1
    const float pot1 = adc0.read("AN_POT_1");
    pot1_valid = pot1 >= 0.0f && pot1 <= EVB_ADC_VREF;
    if (pot1_valid)
    {
        pot1_permille = (uint32_t)(pot1 * 1000.0f / EVB_ADC_VREF + 0.5f);
        app_signal_write_pot1_permille(pot1_permille);
    }
#endif
#if CONFIG_DRIVER_ADC0 == 1 && CONFIG_DRIVER_ADC1 == 1
    const float vbat = adc0.read("I_AN_VBAT");
    const float pot2 = adc1.read("AN_POT_2");
    if (vbat >= 0.0f && pot1_valid && pot2 >= 0.0f && pot2 <= EVB_ADC_VREF)
    {
        app_signal_write_battery_voltage(vbat);
        app_signal_write_pot2_permille((uint32_t)(pot2 * 1000.0f / EVB_ADC_VREF + 0.5f));
        app_signal_write_analog_valid(APP_ANALOG_VALID_VALID);
    }
    else
#endif
    {
        app_signal_write_analog_valid(APP_ANALOG_VALID_INVALID);
    }
#if CONFIG_DRIVER_PWM2 == 1
    evb_rgb_red_run(now_ms, pot1_valid, pot1_permille);
#endif
}
#endif
