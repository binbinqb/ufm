/*
 *  pd system header file
 *  miaofng@2023-03-15 initial version
 */

#include "shell/cmd.h"
#include "ulp/gpio.h"
#include "pduut.h"
#include "pdsig.h"

static uut_mode_t uut_mode;
static char uut_mode_load_inpt[4];
static const char *uut_mode_names[] = UUT_MODE_NAMES;
static const char *uut_pmod_names[] = UUT_PMOD_NAMES;

typedef struct {
	uut_power_mode_t pmod;
	const char *eld_def;
} uut_mode_setting_t;

static uut_mode_setting_t uut_mode_setting_list[] = {
	/*GDET  */ {.pmod=UUT_PMOD_OFF, .eld_def="xxx"},
	/*OFF   */ {.pmod=UUT_PMOD_OFF, .eld_def="xxx"},
	/*REV   */ {.pmod=UUT_PMOD_REV, .eld_def="xxx"},
	/*IQZ   */ {.pmod=UUT_PMOD_IQZ, .eld_def="xxx"},
	/*IDL   */ {.pmod=UUT_PMOD_IDL, .eld_def="xxx"},
	/*PMK   */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
	/*PMKC  */ {.pmod=UUT_PMOD_RUN, .eld_def="xcc"},
	/*JLR   */ {.pmod=UUT_PMOD_RUN, .eld_def="ucu"},
	/*PMK1  */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
	/*PMK2  */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
	/*PMK3  */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
	/*PMK2C */ {.pmod=UUT_PMOD_RUN, .eld_def="xcc"},
	/*PMK3C */ {.pmod=UUT_PMOD_RUN, .eld_def="xcc"},
	/*H21   */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
	/*H12   */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
	/*H13   */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
	/*H12C  */ {.pmod=UUT_PMOD_RUN, .eld_def="xcc"},
	/*H13C  */ {.pmod=UUT_PMOD_RUN, .eld_def="xcc"},
	/*CDP   */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
	/*VDP   */ {.pmod=UUT_PMOD_RUN, .eld_def="uuu"},
};

static int uut_switch_mode(uut_mode_t mode, const char *eld_opts)
{
	int ecode = -1;
	uut_mode_setting_t *setting = &uut_mode_setting_list[mode];
	strcpy(uut_mode_load_inpt, setting->eld_def);
	if(eld_opts) {
		//strcpy(uut_mode_load_inpt, eld_opts);
		for(int i = 0; i < 3; i ++) {
			if(eld_opts[i] != '-') uut_mode_load_inpt[i] = eld_opts[i];
		}
	}

	sys_verify(!sig_can_request(
			CAN_REQ_MODE,
			setting->pmod,
			uut_mode_load_inpt
		)
	);

	bsp_mode(mode);
	uut_mode = mode;
	ecode = 0;

error:
	return ecode;
}

void uut_init(void)
{
	uut_switch_mode(UUT_MODE_OFF, NULL);
}

void uut_update(void)
{
}

static int cmd_mode_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"mode info             get current mode info\n"
		"mode list             list all supported work modes\n"
		"mode [xxx [ucex]]     get/set mode(ucex@eload_input_usb1~3)\n"
	};

	enum {
		CMD_INFO,
		CMD_LIST,
	};

	const char *cmd_list[] = {"info", "list"};
	const char *emsg = CMD_ERR_PARA;
	const char *inpt = NULL;

	int mode = (argc == 1) ? -1 : in_list_str(
		argv[1],
		uut_mode_names,
		UUT_NR_OF_MODES
	);

	if(argc == 1) {
		printf(usage);
		return 0;
	}

	if(mode < 0) {
		int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
		switch(cmd) {
		case CMD_INFO:
			{
				uut_mode_setting_t *setting = &uut_mode_setting_list[uut_mode];
				printf("<+0, {'mode': '%s', 'pmod':'%s', 'eload':'%s'}\n",
					uut_mode_names[uut_mode],
					uut_pmod_names[setting->pmod],
					uut_mode_load_inpt
				);
			}
			return 0;
		case CMD_LIST:
			for(int mode = 0; mode < UUT_NR_OF_MODES; mode ++) {
				uut_mode_setting_t *setting = &uut_mode_setting_list[mode];
				printf("<+0, {'idx':'%02d', 'pmod':'%s', 'eload':'%s', 'mode': '%s'}\n",
					mode,
					uut_pmod_names[setting->pmod],
					setting->eld_def,
					uut_mode_names[mode]
				);
			}
			return 0;
		default:
			sys_verify(1 == 0);
		};
	}

	//parse uce@eload_input settings
	if(argc > 2) {
		inpt = argv[2];
		sys_verify(strlen(inpt) == 3);
		for(int i = 0; i < 3; i ++) {
			sys_verify( \
				(inpt[i] == 'u') || \
				(inpt[i] == 'c') || \
				(inpt[i] == 'e') || \
				(inpt[i] == 'x') || \
				(inpt[i] == '-')
			);
		}
	}

	emsg = CMD_ERR_EXEC;
	sys_verify(!uut_switch_mode((uut_mode_t) mode, inpt));
	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

cmd_t cmd_mode = {"mode", cmd_mode_func, "mode i/f cmds"};
DECLARE_SHELL_CMD(cmd_mode)

static int cmd_host_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"host win		host = win, pdi mode\n"
		"host linux		host = lnx, fct mode\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_WIN,
		CMD_LNX,
	};

	const char *cmd_list[] = {"win", "linux"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	switch(cmd) {
	case CMD_WIN:
		gpio_set("HOST_SEL", 0);
		break;
	case CMD_LNX:
		gpio_set("HOST_SEL", 1);
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

cmd_t cmd_host = {"host", cmd_host_func, "host i/f cmds"};
DECLARE_SHELL_CMD(cmd_host)
