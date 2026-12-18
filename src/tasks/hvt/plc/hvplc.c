/**
 *  2022-07-20 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/74hct595.h"
#include "ulp/spi.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "hvplc.h"
#include <string.h>

char plc_name[9] __nvm = "?UNSET";
plc_config_t plc_config __nvm;
plc_status_t plc_status;

static void plc_init(void)
{
	if(nvm_is_null()) {
		plc_config.used_as_jig = 0;
	}

	memset(&plc_status, 0x00, sizeof(plc_status));
	printf("%16s = '%s'\n", "jig_name", plc_name);
#if WITH_EEPROM == 1
	printf("%16s = %d\n", "pressed", bsp_eedat.pressed);
#endif
}

static void plc_update(void)
{
	int emg = bsp_gpio_get(BSP_GPI_EMG);
	int slc = bsp_gpio_get(BSP_GPI_LC);
	int lcy = bsp_gpio_get(BSP_GPO_LCy);

	emg ^= plc_config.emg_invert;
	slc ^= plc_config.emg_invert;
	emg |= lcy ? slc : 0;

	//update plc_status
	plc_status.estop = emg;
	plc_status.wdt_timeout = cmd_wdt_is_timeout();
}

int main(void)
{
	sys_init();
	bsp_init();
	plc_init(); //must be 1st! needs to set plc_config and etc
	plc_can_init();
	plc_stm_init();
	__enable_interrupt();
	while(1) {
		sys_update();
		bsp_update();
		plc_update();
		plc_can_update();
		plc_stm_update();
	}
}

#include "shell/cmd.h"

static int cmd_plc_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"plc info                show plc current status\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
	};

	const char *cmd_list[] = {"info"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		cmd_return("{'work':'%s', 'test':'%s'}",
			plc_state_names[plc_state_work],
			plc_state_names[plc_state_test]
		);
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(plc_cfg) = {"plc", cmd_plc_func, "plc debug cmds"};

static int cmd_cfg_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"cfg info                show configuration\n"
		"cfg name xx             config fixture name\n"
		"cfg jigy 0/1            config used as jig or plc?\n"
		"cfg emgi 0/1            config polarit=inverted @estop/ls\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_NAME,
		CMD_JIGY,
		CMD_EMGI,
	};

	const char *cmd_list[] = {"info", "name", "jigy", "emgi"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		cmd_return("{'name':'%s', 'jigy':%d, 'emgi':%d}",
			plc_name,
			plc_config.used_as_jig,
			plc_config.emg_invert
		);
	case CMD_NAME:
		if(argc > 2) {
			int bytes = strlen(argv[2]);
			sys_verify(bytes < sizeof(plc_name) - 1);
			strcpy(plc_name, argv[2]);
			sys_alarm(0, plc_can_report_name);
		}
		break;
	case CMD_JIGY:
		sys_verify(argc > 2);
		plc_config.used_as_jig = (argv[2][0] == '1') ? 1 : 0;
		break;
	case CMD_EMGI:
		sys_verify(argc > 2);
		plc_config.emg_invert = (argv[2][0] == '1') ? 1 : 0;
		break;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_cfg) = {"cfg", cmd_cfg_func, "cfg i/f cmds"};
