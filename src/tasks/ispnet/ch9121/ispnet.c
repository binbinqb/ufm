/**
 *  \file test.c
 *  \brief Brief description
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "shell/cmd.h"
#include "shell/shell.h"

GPIO_DECLARE(GPIO_PP0, PC15  , LED_G)
GPIO_DECLARE(GPIO_PP0, DUMMY0, LED_R)

GPIO_DECLARE_AF0(GPIO_AFPP, PB06, UART1_TX)
GPIO_DECLARE_AF0(GPIO_AFIN, PB07, UART1_RX)

GPIO_DECLARE_INV(GPIO_IPU, PA01, IDX0)
GPIO_DECLARE_INV(GPIO_IPU, PA02, IDX1)
GPIO_DECLARE_INV(GPIO_IPU, PA03, IDX2)
GPIO_DECLARE_INV(GPIO_IPU, PA04, IDX3)

int main(void)
{
	sys_init();
	//__enable_interrupt();
	shell_mute(1);
	while(1) {
		sys_update();
	}
}

static int cmd_ispnet_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ISPNET VERSION     get ispnet version info\n"
		"ISPNET IDX         get board index\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_VER,
		CMD_IDX,
	};

	//remove '!' at cmd tail
	{
		char *p = strchr(argv[1], '!');
		if(p) *p = '\0';
	}

	const char *cmd_list[] = {"VERSION", "IDX"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_VER:
		printf("<%+d, GET %s=0x%02x!\n",
			CONFIG_BOARD_ERP,
			cmd_list[cmd],
			CONFIG_BOARD_ERP
		);
		return 0;
	case CMD_IDX:
		{
			int idx = 0;
			idx = (idx << 1) | gpio_get_fast(IDX3);
			idx = (idx << 1) | gpio_get_fast(IDX2);
			idx = (idx << 1) | gpio_get_fast(IDX1);
			idx = (idx << 1) | gpio_get_fast(IDX0);

			printf("<%+d, GET %s=0x%02x!\n",
				idx,
				cmd_list[cmd],
				idx
			);
		}
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_ispnet = {"ISPNET", cmd_ispnet_func, "ispnet cmd i/f"};
DECLARE_SHELL_CMD(cmd_ispnet)
