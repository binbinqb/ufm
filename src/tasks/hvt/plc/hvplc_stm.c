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

plc_state_t plc_state_work;
plc_state_t plc_state_test;
const char *const plc_state_names[] = PLC_STATE_NAMES;
uint32_t plc_sql_id; //sql record id

static int plc_beep_on_expired(void)
{
	led_n(LED_BP_CH_TEST);
	return 0;
}

static int plc_beep(int ms)
{
	led_y(LED_BP_CH_TEST);
	sys_alarm(ms, plc_beep_on_expired);
	return 0;
}

static void plc_switch_test_state(plc_state_t next)
{
	switch(next) {
	case PLC_STATE_PASS:
		led_y(LED_EXT_G);
		break;
	case PLC_STATE_FAIL:
		led_y(LED_EXT_R);
		plc_beep(3000); //auto off after mS
		break;
	case PLC_STATE_BUSY:
		led_f(LED_EXT_Y);
		break;
	default:
		sys_assert(1 == 0);
	}

	plc_state_test = next;
}

static void plc_switch_work_state(plc_state_t next)
{
	switch(next) {
	case PLC_STATE_WORK:
		led_n(LED_BP_CH_WORK);
		led_y(LED_EXT_TG);
		break;
	case PLC_STATE_WARN:
		led_n(LED_BP_CH_WORK);
		led_y(LED_EXT_TY);
		break;
	case PLC_STATE_ESTP:
		led_f(LED_BP_CH_WORK);
		led_y(LED_EXT_TR);
		break;
	case PLC_STATE_LOST:
		led_n(LED_BP_CH_WORK);
		led_y(LED_EXT_TR);
		break;
	case PLC_STATE_INIT:
		break;
	default:
		sys_assert(1 == 0);
	}

	plc_state_work = next;
}

static int plc_on_boot_over(void)
{
	led_combine_set(0,
		(1 << LED_EXT_R) |
		(1 << LED_EXT_G) |
		(1 << LED_EXT_Y)
	);
	led_combine_set(1,
		(1 << LED_EXT_TR) |
		(1 << LED_EXT_TG) |
		(1 << LED_EXT_TY)
	);

	//power-on default = TEST PASS
	plc_status.booting  = 0;
	plc_status.test_ng  = 0;
	plc_status.test_end = 1;
	return 0;
}

void plc_stm_init(void)
{
	plc_state_work = PLC_STATE_INVALID;
	plc_state_test = PLC_STATE_INVALID;
	memset(&plc_status, 0x00, sizeof(plc_status));

	//turn on all led easy for hardware check
	led_y(LED_BP_CH_WORK);
	led_y(LED_EXT_R);
	led_y(LED_EXT_G);
	led_y(LED_EXT_Y);
	led_y(LED_EXT_TR);
	led_y(LED_EXT_TG);
	led_y(LED_EXT_TY);

	plc_status.booting = 1;
	sys_alarm(3000, plc_on_boot_over);
}

void plc_stm_update(void)
{
	plc_state_t next;

	//handle work state machine
	next = PLC_STATE_WORK;
	if(plc_status.wdt_timeout)
		next = PLC_STATE_WARN;
	if(plc_status.lost_ping)
		next = PLC_STATE_LOST;
	if(plc_status.estop)
		next = PLC_STATE_ESTP;
	if(plc_status.booting)
		next = PLC_STATE_INIT;

	if(next != plc_state_work)
		plc_switch_work_state(next);

	//handle test state machine
	if((plc_state_work == PLC_STATE_WORK) || (plc_state_work == PLC_STATE_WARN)) {
		next = PLC_STATE_BUSY;
		if(plc_status.test_end) {
			if(plc_status.test_ng)
				next = PLC_STATE_FAIL;
			else
				next = PLC_STATE_PASS;
		}

		if(next != plc_state_test)
			plc_switch_test_state(next);
	}
}

static int cmd_test_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"TEST PASS               test end with ng = 0\n"
		"TEST FAIL               test end with ng = 1\n"
		"TEST BUSY [sql_id]      testing\n"
		"TEST POLL               ready for test or not?\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_PASS,
		CMD_FAIL,
		CMD_BUSY,
		CMD_POLL,
	};

	const char *cmd_list[] = {"PASS", "FAIL", "BUSY", "POLL"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_PASS:
		plc_status.test_ng  = 0;
		plc_status.test_end = 1;
		break;
	case CMD_FAIL:
		plc_status.test_ng  = 1;
		plc_status.test_end = 1;
		break;
	case CMD_BUSY:
		if(argc > 2) {
			int sql_id;
			sys_verify(!xtoi(argv[2], &sql_id));
			plc_sql_id = (uint32_t) sql_id;
		}
		plc_status.test_end = 0;
		plc_status.test_ng  = 0;
		break;
	case CMD_POLL:
		cmd_return( "{'busy':%d, 'sql':%u}",
			plc_status.test_end ? 0 : 1,
			plc_sql_id
		);
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_test) = {"TEST", cmd_test_func, "test i/f cmds"};
