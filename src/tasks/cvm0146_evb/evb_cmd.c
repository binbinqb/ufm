#include "ulp/sys.h"
#include "shell/cmd.h"
#if CONFIG_DRIVER_I2C0 == 1 && CONFIG_EVB_EEPROM_CMD == 1
#include "ulp/gpio.h"
#include "ulp/i2c.h"
#endif
#if CONFIG_DRIVER_PWM2 == 1 && CONFIG_EVB_RGB_CMD == 1
#include "ulp/pwm.h"
#include <stdlib.h>
#endif
#include <string.h>
#include "cvm0146_evb_cfg.h"

#if CONFIG_DRIVER_SPI1 == 1 && CONFIG_EVB_LIS_CMD == 1
static int lis_cmd(int argc, char **argv)
{
	uint8_t id;
	int xyz[3];
	(void)argc;
	(void)argv;
	if (evb_lis_read_xyz(&id, xyz)) {
		printf("<-1, LIS3DH id=0x%02X\n", id);
		return -1;
	}
	printf("<+0, WHO_AM_I=0x%02X x=%d y=%d z=%d mg\n", id, xyz[0], xyz[1], xyz[2]);
	return 0;
}
DECLARE_CMD(entry_lis_cmd) = {"LIS", lis_cmd, "LIS3DH XYZ in mg"};
#endif

#if CONFIG_DRIVER_PWM2 == 1 && CONFIG_EVB_RGB_CMD == 1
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
			if (end == argv[i+1] || *end)
				return -1;
			if (n < 0 || n > 100)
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

#if CONFIG_DRIVER_I2C0 == 1 && CONFIG_EVB_EEPROM_CMD == 1
extern const gpio_t gpio_EEPROM_WP;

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
	if (failed || !restored)
		return -1;
	return 0;
}
DECLARE_CMD(entry_ee_cmd) = {"EEPROM", ee_cmd, "AT24C128 [test] save/write/verify/restore last 8 bytes"};
#endif
