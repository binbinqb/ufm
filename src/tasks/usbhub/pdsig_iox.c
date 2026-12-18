/**
 *  virtual gpio driver to handle old spi bus based cmiox board
 *  update the gpio status then report to can bus
 *  2023-03-11 miaofng initial version
 *  - not supported yet
 *
 */

#include <intrinsics.h>
#include "ulp/sys.h"
#include "ulp/led.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "common/bitops.h"
#include "ulp/gpio.h"
#include "pdsig.h"
#include "ulp/mcp23s17.h"
#include "ulp/eeprom.h"
#include "ulp/i2c.h"
#include <string.h>

iox_eedat_t iox_eedat;
//static uint32_t iox_imag;

int iox_set_gpio(int idx, int yes)
{
	return 0;
}

int iox_get_gpio(int idx)
{
	return 0;
}

int iox_get_gpio_all(void)
{
	return 0;
}

int iox_init_eedat(void)
{
	memset(&iox_eedat, 0x00, sizeof(iox_eedat));
	eeprom_read(0, &iox_eedat, sizeof(iox_eedat));
	if(!EEDAT_IS_VALID(iox_eedat)) {
		//fill default configuration
		iox_eedat.with_can = 1;
		memset(iox_eedat.name, 0x00, sizeof(iox_eedat.name));
	}

	if(!iox_eedat.with_name) {
		sprintf(iox_eedat.name, "MDL_%04d", iox_eedat.model);
	}

	gpio_set("IOX_ECAN", iox_eedat.with_can ? 1 : 0);
	//report new eedat status to pdplc
	sig_on_eedat_change();
	return IOX_RETRY_MS;
}

void iox_init(void)
{
	//eeprom
	eeprom_chip = EEPROM_CHIP_AT24C02;
	eeprom_addr = 0x01;
	eeprom_i2c  = &i2c1;
	eeprom_i2c->init(100000);
	sys_alarm(0, iox_init_eedat);
}

void iox_update(void)
{
}

int iox_eedat_save(void)
{
	int ecode = eeprom_write(0,
		&iox_eedat,
		sizeof(iox_eedat)
	);
	return ecode;
}

int iox_eedat_inc_push_count(void)
{
	int ecode = -1;
	sys_verify(EEDAT_IS_VALID(iox_eedat));
	iox_eedat.pcnt += 1;
	iox_eedat.ccnt += 1;
	sys_verify(!eeprom_write(
		0,
		&iox_eedat.pcnt,
		sizeof(iox_eedat.pcnt)
	));

	sys_verify(!eeprom_write(
		8,
		&iox_eedat.ccnt,
		sizeof(iox_eedat.ccnt)
	));

	ecode = 0;
error:
	return ecode;
}

int iox_eedat_rst_pcnt(void)
{
	iox_eedat.pcnt = 0;
	return eeprom_write(
		0,
		&iox_eedat.pcnt,
		sizeof(iox_eedat.pcnt)
	);
}

int iox_eedat_rst_ccnt(void)
{
	iox_eedat.ccnt = 0;
	return eeprom_write(
		8,
		&iox_eedat.ccnt,
		sizeof(iox_eedat.ccnt)
	);
}

static int cmd_fixture_func(int argc, char *argv[])
{
	const char *usage = {
		"FIXTURE INFO              get iox board eeprom info\n"
		"FIXTURE TYPE? [5]         get/set fixture type(!!set will clear all eedat)\n"
		"FIXTURE SN? [12]          get/set fixture serial nr\n"
		"FIXTURE PCNT              get probe press counter\n"
		"FIXTURE PCNT RESET        rst probe press counter\n"
		"FIXTURE CCNT              get cable press counter\n"
		"FIXTURE CCNT RESET        rst cable press counter\n"
		"FIXTURE CTRL CAN/SPI      set fixture ctrl bus type\n"
		"FIXTURE NAME FORD2USB     set fixture name(max 8 chars)\n"
	};

	enum {
		CMD_INFO,
		CMD_TYPE,
		CMD_SN,
		CMD_NAME,
		CMD_PUSH,
		CMD_PCNT,
		CMD_CCNT,
		CMD_CTRL,
	};

	const char *cmd_list[] = {"INFO", "TYPE?", "SN?", "NAME", "PUSHED?", "PCNT", "CCNT", "CTRL"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	switch(cmd) {
	case CMD_INFO:
		printf("<+0, {'type':'%s', 'sn':'#%d', 'pcnt':%d, 'ccnt':%d, 'ctrl':'%s', 'valid':%d}\n",
			iox_eedat.name,
			iox_eedat.sn,
			iox_eedat.pcnt,
			iox_eedat.ccnt,
			iox_eedat.with_can ? "CAN" : "SPI",
			EEDAT_IS_VALID(iox_eedat) ? 1 : 0
		);
		return 0;
	case CMD_TYPE:
		if(argc == 2) {
			printf("<%+d, fixture_type\n", iox_eedat.model);
			return 0;
		}
		else {
			int model;
			sys_verify(!xtoi(argv[2], &model));
			emsg = CMD_ERR_EXEC;
			if(iox_eedat.model != model) {
				//change to new model, re-init eeprom contents
				memset(&iox_eedat, 0x00, sizeof(iox_eedat));
				iox_eedat.model = model;
				sprintf(iox_eedat.name, "MDL_%04d", iox_eedat.model);
				iox_eedat.magic = IOX_MAGIC;
				sys_verify(!iox_eedat_save());
			}
		}
		break;

	case CMD_PUSH:
	case CMD_PCNT:
		if(argc == 2) {
			printf("<%+d, probe_press_counter\n", iox_eedat.pcnt);
			return 0;
		}
		else {
			sys_verify(!strcmp(argv[2], "RESET"));
			emsg = CMD_ERR_EXEC;
			sys_verify(!iox_eedat_rst_pcnt());
		}
		break;
	case CMD_CCNT:
		if(argc == 2) {
			printf("<%+d, cable_press_counter\n", iox_eedat.ccnt);
			return 0;
		}
		else {
			sys_verify(!strcmp(argv[2], "RESET"));
			emsg = CMD_ERR_EXEC;
			sys_verify(!iox_eedat_rst_ccnt());
		}
		break;
	case CMD_SN:
		if(argc == 2) {
			printf("<%+d, fixture_sn\n", iox_eedat.sn);
			return 0;
		}
		else {
			int sn;
			sys_verify(!xtoi(argv[2], &sn));
			emsg = CMD_ERR_EXEC;
			iox_eedat.sn = sn;
			sys_verify(!iox_eedat_save());
		}
		break;
	case CMD_NAME:
		if(argc == 2) {
			printf("<+0, %s\n", iox_eedat.name);
			return 0;
		}
		else {
			sys_verify(strlen(argv[2]) <= 8);
			emsg = CMD_ERR_EXEC;
			strcpy(iox_eedat.name, argv[2]);
			iox_eedat.with_name = 1;
			sys_verify(!iox_eedat_save());
		}
		break;
	case CMD_CTRL:
		{
			enum {
				CTRL_BY_CAN,
				CTRL_BY_SPI,
			};

			const char *bus_list[] = {"CAN", "SPI"};
			int bus = in_list_str(argv[2], bus_list, sizeof(bus_list) / sizeof(bus_list[0]));
			sys_verify(bus >= 0);
			emsg = CMD_ERR_EXEC;
			iox_eedat.with_can = (bus == CTRL_BY_CAN) ? 1 : 0;
			sys_verify(!iox_eedat_save());
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_fixture = {"FIXTURE", cmd_fixture_func, "fixture i/f cmds"};
DECLARE_SHELL_CMD(cmd_fixture)
