/**
 *  rut.c
 *  miaofng@2023-02-08 initial version based on hvctrl board
 */

#include "ulp/sys.h"
#include "ulp/gpio.h"
#include <string.h>
#include "shell/cmd.h"
#include "hvctrl.h"
#include "common/bitops.h"

#if defined(__CC_ARM)
#pragma diag_suppress 1296 /*suppress warning: extended constant initialiser ..*/
#endif

static int bsp_gpio_on_set_dmm2xx(int gpio, int yes)
{
	if(yes) gpio_set_multi("RUT_DMM*", 0);
	return 0;
}

//rut board relay control
GPIO_DECLARE(GPIO_PP0, PE07, RUT_LV2UG)
GPIO_DECLARE_WITH_CB(GPIO_PP0, PE08, RUT_DMM2AB , bsp_gpio_on_set_dmm2xx)
GPIO_DECLARE_WITH_CB(GPIO_PP0, PE09, RUT_DMM2UG , bsp_gpio_on_set_dmm2xx)
GPIO_DECLARE_WITH_CB(GPIO_PP0, PE10, RUT_DMM2HVI, bsp_gpio_on_set_dmm2xx)
GPIO_DECLARE_WITH_CB(GPIO_PP0, PE11, RUT_DMM2PRB, bsp_gpio_on_set_dmm2xx)
GPIO_DECLARE(GPIO_PP0, PE12, RUT_EHV2A)
GPIO_DECLARE(GPIO_PP0, PB01, RUT_CAN2AB)

enum {
	LV2UG,
	DMM2AB,
	DMM2UG,
	DMM2HVI,
	DMM2PRB,
	EHV2A,
	CAN2AB,
	RUT_NR_OF_GPIO,
};

static const int rut_gpio_list[] = {
	GPIO_HANDLE(RUT_LV2UG  ),
	GPIO_HANDLE(RUT_DMM2AB ),
	GPIO_HANDLE(RUT_DMM2UG ),
	GPIO_HANDLE(RUT_DMM2HVI),
	GPIO_HANDLE(RUT_DMM2PRB),
	GPIO_HANDLE(RUT_EHV2A  ),
	GPIO_HANDLE(RUT_CAN2AB ),
};

static void hvt_rut_switch(int relays)
{
	for(int i = 0; i < RUT_NR_OF_GPIO; i ++) {
		int yes = relays & (1 << i);
		gpio_set_h(rut_gpio_list[i], yes);
	}
}

/* note:
- seq must identify with irt_mode_t@hvt.h!!!
- the '-' of hipot always connect to bus B(directly or through dmm_i)
- always pass all high voltage relay(hv1-16 still be used in lv test)
*/
int hvt_rut_mode(hvt_mode_t mode)
{
	int ecode = -1;
	#define RLY(n) (1 << n)
	static const int images[] = {
		RLY(LV2UG)|RLY(DMM2UG),              /*HVW*/
		RLY(LV2UG)|RLY(DMM2HVI),             /*HVR*/
		RLY(LV2UG)|RLY(DMM2UG)|RLY(EHV2A),   /*IRT*/
		RLY(LV2UG)|RLY(DMM2AB),              /*L2T*/
		RLY(LV2UG)|RLY(DMM2UG)|RLY(CAN2AB),  /*CAN*/

		RLY(EHV2A)|RLY(DMM2AB),              /*VHV*/
		RLY(LV2UG)|RLY(DMM2UG),              /*VLV*/
		RLY(DMM2PRB),                        /*RMX - measure with dmm*/
		0x00,                                /*RPB - measure with adc*/

		0x00,                                /*OFF*/
	};

	sys_verify(HVT_MODE_IS_VALID(mode));
	hvt_rut_switch(images[mode]);
	ecode = 0;
error:
	return ecode;
}

static int cmd_rut_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"rut dump               dump rut board each relay status\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_DUMP,
	};

	const char *cmd_list[] = {
		"dump",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_DUMP:
		shell_execute(NULL, "GPIO RUT*");
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_rut = {"rut", cmd_rut_func, "rut cmds"};
DECLARE_SHELL_CMD(cmd_rut)
