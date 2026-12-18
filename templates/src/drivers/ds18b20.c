/**
 *  \file ds18b20.c
 *  \brief
 *  2021-06-15 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/ds18b20.h"
#include "ulp/gpio.h"

const ds18b20_t *ds18b20_cmd = NULL;

//rom cmds
#define ROM_SEARCH      0xF0  //for slave discovery
#define ROM_READ        0x33  //read 64bit ROM when only one slave exist
#define ROM_MATCH       0x55  //select specified slave, others will sleep until next reset pulse
#define ROM_SKIP        0xCC  //for simultaneous conversions purpose and etc to bypass ROM process

//alarm cmds
#define ALARM_SEARCH    0xEC  //=ROM_SEARCH except only slave in alarm state will response

//function cmds
#define CONVERT_T       0x44  //initiates thermal conversion
#define RD_SCRATCH      0xBE  //r total 9 bytes
#define WR_SCRATCH      0x4E  //w TH+TL+CFG
#define CP_SCRATCH      0x48  //scratch -> eeprom
#define RC_SCRATCH      0xB8  //eeprom -> scratch
#define RD_POWER        0xB4  //1bit 0 indicates parasite supply mode

#define DQ_SET(slave) slave->dq_set()
#define DQ_CLR(slave) slave->dq_clr()
#define DQ_GET(slave) slave->dq_get()

static int _wait(const ds18b20_t *slave, int expect, int uS_max)
{
	int level, ecode = -1;
	for(int us = 0; us < uS_max; us += 1) {
		level = DQ_GET(slave);
		if(level == expect) {
			ecode = 0;
			break;
		}
		udelay(1);
	}

	//udelay(10); //for bus lvl stable
	return ecode;
}

/*measure by scope
udelay(90) -> 95uS
udelay(08) -> 13uS ... :(
udelay(03) -> 08uS
*/
#define W1_L_uS 8  //<15uS && >1uS
#define W1_H_uS 90
#define W0_L_uS 90 //>60uS && <120uS
#define W0_H_uS 8

static inline void _wbit(const ds18b20_t *slave, int level)
{
	//note: 60uS < pulse@0 < 120uS, 1uS < pulse@1 < 15uS
	DQ_CLR(slave);
	udelay(level ? (W1_L_uS - 5) : (W0_L_uS - 5));
	DQ_SET(slave);
	udelay(level ? (W1_H_uS - 5) : (W0_H_uS - 5));
}

/*measured by scope, with write 0@udelay(1)
RD 1 ->  6uS low pulse(1uS + misc 5uS)
RD 0 -> 30uS low pulse
*/
static inline int _rbit(const ds18b20_t *slave)
{
	DQ_CLR(slave);
	udelay(1);
	DQ_SET(slave);
	//in case of rx 1, level should be high in less than 15uS
	udelay(5);
	int high = DQ_GET(slave);
	udelay(50);
	return high;
}

static void _wbyte(const ds18b20_t *slave, uint8_t data)
{
	//lsb tx first
	for(int i = 0; i < 8; i ++) {
		int yes = (data & (1 << i)) ? 1 : 0;
		_wbit(slave, yes);
	}
}

static uint8_t _rbyte(const ds18b20_t *slave)
{
	uint8_t data = 0;

	//lsb rx first
	for(int i = 0; i < 8; i ++) {
		int yes = _rbit(slave);
		data |= yes ? (1 << i) : 0;
	}

	return data;
}

/*measure by scope
____               30uS-> _ 115uS ___________
    |______497uS_________| |_____|
*/
#pragma optimize=no_code_motion
int ds18b20_reset(const ds18b20_t *slave)
{
	int ecode;
	DQ_CLR(slave);
	udelay(480); //at least 480uS
	DQ_SET(slave);

#if 0
	//wait for dq be pull-up by resistor
	ecode = -1;
	sys_verify(!_wait(dq, 1, 5)); //no more than 5uS, typical=1uS
#else
	udelay(1);
#endif

	//wait for dq be pull-dn by slave
	ecode = -2;
	sys_verify(!_wait(slave, 0, 150));

	udelay(200);
	ecode = -3;
	sys_verify(DQ_GET(slave) == 1);
	ecode = 0;

error:
	return ecode;
}

int ds18b20_start_convert(const ds18b20_t *slave)
{
	int ecode;
	sys_verify(!(ecode = ds18b20_reset(slave)));
	_wbyte(slave, ROM_SKIP);
	_wbyte(slave, CONVERT_T);

error:
	return ecode;
}

/*measure by scope:
0 -> low level pulse width = 30uS
1 -> low level pulse width = 9.7uS
*/
int ds18b20_poll(const ds18b20_t *slave)
{
	return _rbit(slave) ? DS18B20_E_OK : - DS18B20_E_BUSY;
}

int ds18b20_read(const ds18b20_t *slave, float *result)
{
	uint8_t lsb, msb;
	int ecode, data;
	sys_verify(!(ecode = ds18b20_reset(slave)));
	_wbyte(slave, ROM_SKIP);
	_wbyte(slave, RD_SCRATCH);
	udelay(100); //easy for scope view
	lsb = _rbyte(slave);
	msb = _rbyte(slave);

	data = ((uint16_t) msb << 8) | lsb;
	*result = data * (1.0 / 16);

error:
	return ecode;
}

#if CONFIG_LIB_SHELL == 1
#include "shell/cmd.h"

static int cmd_ds18b20_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ds18b20 rst         reset then wait for presence signal\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_RST,
		CMD_POLL,
		CMD_READ,
	};

	const char *cmd_list[] = {
		"rst",
		"poll",
		"read",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	char line[32];
	int busy, ecode;
	float cel;

	switch(cmd) {
	case CMD_RST:
		asm("sim");
		ecode = ds18b20_reset(ds18b20_cmd);
		asm("rim");
		sprintf(line, "cmd exec error(%d)\n", ecode);
		if(ecode) cmd_error_exec(line);
		asm("sim");
		ds18b20_start_convert(ds18b20_cmd);
		udelay(400);
		ds18b20_poll(ds18b20_cmd);
		asm("rim");
		break;
	case CMD_POLL:
		busy = ds18b20_poll(ds18b20_cmd);
		printf("<%+d, %s\n", busy, busy ? "BUSY" : "READY");
		return 0;
	case CMD_READ:
		emsg = CMD_ERR_EXEC;
		asm("sim");
		ecode = ds18b20_read(ds18b20_cmd, &cel);
		udelay(400);
		ds18b20_start_convert(ds18b20_cmd);
		asm("rim");
		sys_verify(!ecode);
		printf("<%+.3f, CEL\n", cel);
		return 0;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_ds18b20 = {"ds18b20", cmd_ds18b20_func, "ds18b20 cmds"};
DECLARE_SHELL_CMD(cmd_ds18b20)
#endif
