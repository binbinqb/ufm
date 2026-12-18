/*
 *	dusk@2010/00/00 initial version
 *  miaofng@2022/09/16 rewrite with new api standard
 */

#include "ulp/i2c.h"
#include "ulp/eeprom.h"

#if CONFIG_DRIVER_I2C1 == 1
__weak const i2c_bus_t *eeprom_i2c = &i2c1;
#else
__weak const i2c_bus_t *eeprom_i2c = &i2c2;
#endif

__weak eeprom_chip_t eeprom_chip = EEPROM_CHIP_AT24C02;
__weak uint8_t eeprom_addr = 0x00; //chip addr pin input

int at24cxx_write(int addr, const void *buf, int len, int CHIP, int ALEN, int PGSZ)
{
	int ecode = -1;
	time_t deadline = time_get(1000);
	const uint8_t *data = buf;
	int left = len;
	while(left > 0) {
		while(eeprom_i2c->poll(CHIP)) {
			sys_verify(time_left(deadline) > 0);
		}

		int pofst = addr & (PGSZ - 1);
		int bytes = (left > PGSZ) ? PGSZ : left;
		bytes -= (pofst + bytes > PGSZ) ? (pofst + bytes - PGSZ) : 0;
		sys_verify(!eeprom_i2c->wbuf(CHIP, addr, ALEN, data, bytes));

		left -= bytes;
		data += bytes;
		addr += bytes;
	}

	ecode = 0;
error:
	return ecode;
}

int at24cxx_read(int addr, void *buf, int len, int CHIP, int ALEN)
{
	return eeprom_i2c->rbuf(CHIP, addr, ALEN, buf, len);
}

/*1010 A2 A1 A0 R/W*/
#define AT24C02_CHIP (0xA0 | (eeprom_addr << 1))
#define AT24C02_ALEN 0x01
#define AT24C02_PGSZ 0x08

int eeprom_write(int addr, const void *buf, int len)
{
	int ecode = -1;
	switch(eeprom_chip) {
	case EEPROM_CHIP_AT24C02:
		ecode = at24cxx_write(addr, buf, len,
			AT24C02_CHIP,
			AT24C02_ALEN,
			AT24C02_PGSZ
		);
		break;

	default:
		break;
	}

	return ecode;
}

int eeprom_read(int addr, void *buf, int len)
{
	int ecode = -1;
	switch(eeprom_chip) {
	case EEPROM_CHIP_AT24C02:
		ecode = at24cxx_read(addr, buf, len,
			AT24C02_CHIP,
			AT24C02_ALEN
		);
		break;

	default:
		break;
	}

	return ecode;
}

#include "shell/cmd.h"
#include "common/ulib.h"

static int cmd_eeprom_dump(int addr, int size)
{
	int ecode = -1;
	uint8_t *data = sys_malloc(size);
	sys_verify(data != NULL);
	sys_verify(!eeprom_read(addr, data, size));
	char prefix[12];
	sprintf(prefix, "EE%04X +", addr);
	hexdump(prefix, data, size);

	ecode = 0;
error:
	if(data) sys_free(data);
	return ecode;
}

static int cmd_eeprom_empt(int addr, int size, uint8_t val)
{
	int ecode = -1;
	uint8_t *data = sys_malloc(size);
	sys_verify(data != NULL);
	memset(data, val, size);
	sys_verify(!eeprom_write(addr, data, size));
	ecode = 0;
error:
	if(data) sys_free(data);
	return ecode;
}

static int cmd_eeprom_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ee dump [addr [size]]    dump eeprom contens, default=[0, [64]]\n"
		"ee empt [addr [size]]    fill eeprom to 0xFF, default=[0, [64]]\n"
		"ee edit addr d0 d1 ..    modify eeprom contents\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_DUMP,
		CMD_EDIT,
		CMD_EMPT,
	};

	const char *cmd_list[] = {"dump", "edit", "empt"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_DUMP:
		{
			int addr = 0;
			int size = 64;
			switch(argc) {
			case 4: sys_verify(!xtoi(argv[3], &size));
			case 3: sys_verify(!xtoi(argv[2], &addr));
			case 2: break;
			default:
				sys_verify(1 == 0);
			}

			sys_verify((size >= 0) && (size <= 4096));
			sys_verify(addr >= 0);
			emsg = CMD_ERR_EXEC;
			sys_verify(!cmd_eeprom_dump(addr, size));
		}
		break;

	case CMD_EMPT:
		{
			int addr = 0;
			int size = 64;
			switch(argc) {
			case 4: sys_verify(!xtoi(argv[3], &size));
			case 3: sys_verify(!xtoi(argv[2], &addr));
			case 2: break;
			default:
				sys_verify(1 == 0);
			}

			sys_verify((size >= 0) && (size <= 4096));
			sys_verify(addr >= 0);
			emsg = CMD_ERR_EXEC;
			sys_verify(!cmd_eeprom_empt(addr, size, 0xFF));
		}
		break;

	case CMD_EDIT:
		{
			int i, addr, para;
			uint8_t data[16];
			sys_verify(argc >= 4);
			sys_verify(!xtoi(argv[2], &addr));
			sys_verify(addr >= 0);

			for(i = 3; i < argc; i ++) {
				sys_verify(!xtoi(argv[i], &para));
				data[i - 3] = (uint8_t) para;
			}

			emsg = CMD_ERR_EXEC;
			int t0 = time_get(0);
			sys_verify(!eeprom_write(addr, data, argc - 3));
			printf("<+0, OK(%dmS)!\n", - time_left(t0));
			return 0;
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_eeprom = {"ee", cmd_eeprom_func, "eeprom debug cmds"};
DECLARE_SHELL_CMD(cmd_eeprom)
