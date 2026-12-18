/*
 *	miaofng@2023-07-05 initial version
 */

#include "ulp/sys.h"
#include "ulp/i2c.h"
#include "ulp/ltr381.h"
#include <stdint.h>
#include <stdio.h>
#include "common/color.h"
#include <string.h>

static i2c_bus_t *ltr_i2c = NULL;
static uint8_t ltr_gain;
static uint8_t ltr_bits;

#define WITH_INT 0
#define LTR_ADDR             (0xA6)
#define LTR_PART_ID          (0xC2)

#define REG_CTRL             (0x00)
#define REG_RATE             (0x04)
#define REG_GAIN             (0x05)
#define REG_ID               (0x06)
#define REG_STATUS           (0x07)
#define REG_IR               (0x0A) //0A(lsb)..0C(msb)
#define REG_G                (0x0D) //0D(lsb)..0F(msb)
#define REG_R                (0x10) //10(lsb)..12(msb)
#define REG_B                (0x13) //13(lsb)..15(msb)
#define REG_ICFG             (0x19) //interrupt config
#define REG_IPST             (0x1A) //interrupt persist setting
#define REG_IMAX             (0x21) //21(lsb)..23(msb), interrupt upper threshold
#define REG_IMIN             (0x24) //24(lsb)..26(msb), interrupt lower threshold

#define REG_STATUS_PWR       (1 << 5) //power-on occured
#define REG_STATUS_IRQ       (1 << 4) //irq is triggered
#define REG_STATUS_NEW       (1 << 3) //new data is valid

#define wreg(reg, v) do { \
	int val = v; \
	sys_verify(!ltr_i2c->wbuf(LTR_ADDR, reg, 1, &val, 1)); \
} while(0)

#define rreg(reg, val) \
	sys_verify(!ltr_i2c->rbuf(LTR_ADDR, reg, 1, val, 1))

#define wdat(reg, v) do { \
	int val = v; \
	sys_verify(!ltr_i2c->wbuf(LTR_ADDR, reg, 1, &val, 3)); \
} while(0)

#define rdat(reg, val) \
	sys_verify(!ltr_i2c->rbuf(LTR_ADDR, reg, 1, val, 3))

int ltr381_init(i2c_bus_t *i2c)
{
	int ecode = -1;
	int id, status;

	ltr_i2c = i2c;
	rreg(REG_ID, &id);
	sys_verify(id == LTR_PART_ID);
	wreg(REG_CTRL, 0x06); //activate all rgb+ir channel

	sys_verify(!ltr381_config_gain(LTR381_G_X18));
	sys_verify(!ltr381_config_rate(LTR381_RATE_50MS, LTR381_17BIT_50MS));

	//config irq
	wdat(REG_IMAX, 0x0FFFFF); //20bit
	wdat(REG_IMIN, 0x0FFFFF); //so als value will always trig the irq
	wreg(REG_ICFG, 0x14); //select als/green ch, irq enable
	wreg(REG_IPST, 0x00); //every als value out of threshold

	rreg(REG_STATUS, &status);
	ecode = 0;
error:
	return ecode;
}

int ltr381_config_gain(ltr381_gain_t g)
{
	int ecode = -1;
	wreg(REG_GAIN, g);
	ltr_gain = g;
	ecode = 0;
error:
	return ecode;
}

int ltr381_config_rate(ltr381_rate_t rate, ltr381_bits_t bits)
{
	int ecode = -1;
	wreg(REG_RATE, (bits << 4) | rate);
	ltr_bits = bits;
	ecode = 0;
error:
	return ecode;
}

int ltr381_poll(void)
{
	int ecode = -1;
	int status;
	rreg(REG_STATUS, &status);

	ecode = 0;
error:
	return ecode ? 0 : (status & REG_STATUS_NEW);
}

#if 0
int ltr381_read_lux(float *plux)
{
	static const float factor_gain[] = {1, 3, 6, 9, 18};
	static const float factor_bits[] = {4, 2, 1, 0.5, 0.25};

	int ecode = -1;
	unsigned ir = 0, g = 0;

	rdat(REG_IR, &ir);
	rdat(REG_G , &g );

	//lux formula, refer to page 24 of ltr-381 datasheet
	float lux = 0.8 * g / (factor_gain[ltr_gain] * factor_bits[ltr_bits]) * (1 - 0.033 * ir / (g + 0.001));
	*plux = lux;
	ecode = 0;
error:
	return ecode;
}
#endif

int ltr381_read_raw(ltr381_raw_t *raw)
{
	int ecode = -1;
#if 0
	memset(raw, 0x00, sizeof(ltr381_raw_t));
	rdat(REG_IR, &raw->ir);
	rdat(REG_R, &raw->r);
	rdat(REG_G, &raw->g);
	rdat(REG_B, &raw->b);
#else
	uint8_t buf[12];
	sys_verify(!ltr_i2c->rbuf(LTR_ADDR, REG_IR, 1, buf, sizeof(buf)));
	memset(raw, 0x00, sizeof(ltr381_raw_t));
	memcpy(&raw->ir, &buf[0], 3);
	memcpy(&raw->g , &buf[3], 3);
	memcpy(&raw->r , &buf[6], 3);
	memcpy(&raw->b , &buf[9], 3);
#endif
	ecode = 0;
error:
	return ecode;
}

#if 1
#include "shell/cmd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cmd_ltr_func(int argc, char *argv[])
{
	const char *usage = {
		"usage: \n"
		"ltr read		    read raw r/g/b data\n"
		"ltr lumi           read lumi info\n"
	};

	enum {CMD_READ, CMD_LUMI};
	const char *cmd_list[] = {"read", "lumi"};
	const char *emsg = CMD_ERR_PARA;

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	switch(cmd) {
	case CMD_READ:
		{
			ltr381_raw_t raw;
			emsg = CMD_ERR_EXEC;
			sys_verify(!ltr381_read_raw(&raw));
			printf("<+0, {'r': %d, 'g': %d, 'b': %d, 'ir': %d}\n",
				raw.r,
				raw.g,
				raw.b,
				raw.ir
			);
		}
		return 0;

#if 0
	case CMD_LUMI:
		{
			float lux;
			emsg = CMD_ERR_EXEC;
			sys_verify(!ltr381_read_lux(&lux));
			printf("<+0, {'lux': %.3f}\n", lux);
		}
		return 0;
#endif

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_ltr = {"ltr", cmd_ltr_func, "ltr381 debug cmds"};
DECLARE_SHELL_CMD(cmd_ltr)
#endif
