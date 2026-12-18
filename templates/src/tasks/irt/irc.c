/**
 *  irc.c
 *  for new irc board core mcu
 *  2021-06-24 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "shell/cmd.h"
#include "ulp/nvm.h"
#include "irc.h"
#include "common/circbuf.h"
#include "ulp/can.h"
#include <string.h>

circbuf_t irc_instr_q;
static circbuf_t irc_state_q;
irt_instr_t irc_instr_last;
static can_msg_t irc_can_rxmsg;
static can_msg_t irc_can_txmsg;
static time_t irc_timer_ping;
static int irc_measure_ms;
static uint8_t irt_with_vcmp; //dmm VCMP output will be used

int irc_ping(void)
{
	irc_can_txmsg.id = CAN_ID_PING;
	irc_can_txmsg.dlc = 0;
	return bsp_can_send(&irc_can_txmsg);
}

int irc_ping_enable(int yes)
{
	irt_sdbg_t *sdbg = (irt_sdbg_t *) irc_can_txmsg.data;
	memset(sdbg, 0x00, 8);
	sdbg->dest = 0xFF;
	sdbg->ping_y = 1;
	sdbg->ping = yes;
	irc_can_txmsg.id = CAN_ID_SDBG;
	irc_can_txmsg.dlc = sizeof(irt_sdbg_t);
	return bsp_can_send(&irc_can_txmsg);
}

int irc_dump(int slot)
{
	int ecode = -1;
	irt_sdbg_t *sdbg = (irt_sdbg_t *) irc_can_txmsg.data;
	memset(sdbg, 0x00, 8);
	sdbg->dest = slot;
	sdbg->dump_y = 1;
	irc_can_txmsg.id = CAN_ID_SDBG;
	irc_can_txmsg.dlc = sizeof(irt_sdbg_t);

	bsp_dump.slot = 0xFF;
	sys_verify(!bsp_can_send(&irc_can_txmsg));
	sys_mdelay(10);
	sys_verify(bsp_dump.slot == slot);
	ecode = 0;

error:
	return ecode;
}

int irc_mode(int mode)
{
	int ecode = -1;
	sys_ecode = 0;
	buf_flush(&irc_instr_q);
	buf_flush(&irc_state_q);

	gpio_set_fast(LV_CTRL, 0);
	bsp_rut_mode(IRT_MODE_OFF);
	sys_mdelay(IRT_RLY_MS);
	irc_can_txmsg.id = CAN_ID_MODE;
	irc_can_txmsg.dlc = 1;
	irc_can_txmsg.data[0] = (uint8_t) mode;
	sys_verify(!bsp_can_send(&irc_can_txmsg));
	for(int i = 0; i < 3; i ++) {
		bsp_rut_mode(IRT_MODE(mode));
		sys_mdelay(IRT_RLY_MS);
	}

	irt_mode = IRT_MODE(mode);
	if(irt_mode_has_lv()) {
		gpio_set_fast(LV_CTRL, 1);
	}

	ecode = 0;
error:
	return ecode;
}

int irc_switch(const irt_instr_t *instr)
{
	irc_can_txmsg.id = CAN_ID_EXEC;
	irc_can_txmsg.dlc = sizeof(irt_instr_t);
	memcpy(irc_can_txmsg.data, instr, sizeof(irt_instr_t));
	return bsp_can_send(&irc_can_txmsg);
}

static void irc_measure(void)
{
	int timeout_ms;
	uint8_t lv_y = irt_mode_has_lv();
	uint8_t hv_y = irt_mode_has_hv();
	uint8_t is_y = irt_mode_has_is();
	uint8_t state = 0;
	uint8_t hv_good;
	sys_mdelay(IRT_RLY_MS);
	if(is_y) gpio_set_fast(IS_CTRL, 1);
	if(hv_y) {
		gpio_set_fast(HV_CTRL, 1);
		time_t deadline = time_get(IRT_PSUP_MS);
		while(time_left(deadline) > 0) {
			sys_mdelay(1);
			hv_good = gpio_get_fast(HV_GOOD);
			if(hv_good) break;
		}
	}

	//dmm handshake
	sys_mdelay(irc_measure_ms);
	timeout_ms = irt_with_vcmp ? IRT_VCMP_MS : 0;
	if(bsp_dmm_trig(timeout_ms)) {
		sys_ecode = IRT_E_DMM;
		goto error;
	}

	/*record the power state
	lv_y only(such as L4R mode) will not record power status
	*/
	if(hv_y || is_y) {
		int lv_good = gpio_get_fast(LV_GOOD);
		int hv_good = gpio_get_fast(HV_GOOD);
		int is_good = gpio_get_fast(IS_GOOD);

		if(!lv_good) {
			//irc will re-enable it until next Ux instr
			gpio_set_fast(LV_CTRL, 0);
		}

		state |= lv_good ? IRC_STATE_LVG : 0;
		state |= hv_good ? IRC_STATE_HVG : 0;
		state |= is_good ? IRC_STATE_ISG : 0;
		if(buf_left(&irc_state_q) < 1) {
			sys_ecode = IRT_E_QST_FULL;
			goto error;
		}
		buf_push(&irc_state_q, &state, 1);
	}

error:
	//turn off all power source
	if(is_y) gpio_set_fast(IS_CTRL, 0);
	if(hv_y) gpio_set_fast(HV_CTRL, 0);

	if(hv_y) {
		time_t deadline = time_get(IRT_PSDN_MS);
		while(time_left(deadline) > 0) {
			sys_mdelay(1);
			hv_good = gpio_get_fast(HV_GOOD);
			if(hv_good) break;
		}

		if(hv_y && (!hv_good)) {
			sys_ecode = IRT_E_HV_DN;
		}
	}
}

int irc_exec(const irt_instr_t *instr)
{
	int ecode = -1;
	switch(instr->code) {
	case IRT_CODE_U:
		if(irt_mode_has_lv()) {
			gpio_set_fast(LV_CTRL, 1);
		}
	case IRT_CODE_G:
	case IRT_CODE_A:
		sys_verify(!irc_switch(instr));
		sys_mdelay(IRT_RLY_MS);
		if((irt_mode >= IRT_MODE_RPB) && (irt_mode <= IRT_MODE_RX2)) {
			/*
			probe +: IBUS_A/B/U/G
			probe -: ILINE or IPROBE
			sense +: VBUS_A/B/U/G
			sense -: VLINE or VPROBE
			so a line contact any one bus should do a measurement
			*/
			irc_measure();
		}
		break;
	case IRT_CODE_B:
		sys_verify(!irc_switch(instr));
		sys_mdelay(IRT_RLY_MS);
		if((irt_mode >= IRT_MODE_HVR) && (irt_mode <= IRT_MODE_RX2)) {
			irc_measure();
		}
		break;
	case IRT_CODE_X:
		sys_verify(!irc_switch(instr));
		sys_mdelay(IRT_RLY_MS);
		break;
	case IRT_CODE_W:
		sys_mdelay(instr->para);
		break;
	case IRT_CODE_MX_NEW:
		sys_verify(!irc_switch(instr));
		sys_verify(!irm_new(instr));
		break;
	case IRT_CODE_MX_ADD:
		sys_verify(!irm_add(instr)); //local emulate first
		sys_verify(!irc_switch(instr));
		break;
	case IRT_CODE_MX_SEL:
		sys_verify(!irm_sel(instr)); //local emulate first
		sys_verify(!irc_switch(instr));
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

static uint32_t irc_instr_q_data[IRC_INSTR_QSZ];
static uint8_t  irc_state_q_data[IRC_INSTR_QSZ];

void irc_init(void)
{
	irm_init();
	irc_instr_q.data = (char*) irc_instr_q_data;
	irc_state_q.data = (char*) irc_state_q_data;
	irc_instr_q.totalsize = sizeof(irc_instr_q_data);
	irc_state_q.totalsize = sizeof(irc_state_q_data);
	buf_init(&irc_instr_q, 0);
	buf_init(&irc_state_q, 0);
	sys_emsg = NULL; //force to use sys_emsg_list
	memset(&irc_can_txmsg, 0x00, sizeof(can_msg_t));
	memset(&irc_can_rxmsg, 0x00, sizeof(can_msg_t));
	irc_timer_ping = time_get(IRT_PING_MS);
	irc_measure_ms = IRT_RLY_MS;
	irt_with_vcmp = 1;
}

void __sys_update(void)
{
	bsp_update();
	if(time_left(irc_timer_ping) < 0) {
		irc_timer_ping = time_get(IRT_PING_MS);
		irc_ping();
	}
}

void main(void)
{
	sys_init();
	shell_mute(NULL);
	__enable_interrupt();
	bsp_init();
	irc_init();
	int gpio_le_rx = gpio_handle("LE_RX");

	/*note: sys_update will be called inside
	oled display, total process lasts about 3.5s
	then printf a banner indicates booted. pc
	test routine must wait during this process,
	because slot card also wait 1s then identify the
	slot nr when booting*/
	bsp_oled_show_logo();
	bsp_dps_init();
	irc_mode(IRT_MODE_OFF);
	printf(ANSI_FONT_MAGENTA);
	printf("note: cmd with 'hv/lv/is' prefix will redirect to slave mcus ..\n");
	printf("booted in %d mS\n", time_get(0));
	printf(ANSI_FONT_DEF);

	while(1) {
		int ecode;
		sys_update();
		/*do not excute cmds in case sys has error
		keep the error scene until 'mode' cmd*/
		sys_verify(!sys_ecode);
		ecode = IRT_E_SLOT;
		sys_verify(gpio_get_h(gpio_le_rx) == 1);
		if(buf_pop(&irc_instr_q, &irc_instr_last, sizeof(irt_instr_t))) {
			ecode = IRT_E_INSTR;
			sys_verify(!irc_exec(&irc_instr_last));
		}
		continue;

error:
		if(!sys_ecode) {
			/*sys_ecode have more detail error info,
			so it has higher priority*/
			sys_ecode = ecode;
		}

		/*error process, note: cmd '*RST' or 'irt mode xxx'
		could bring back it to normal*/
		bsp_oled_show_error(-sys_ecode, sys_translate(sys_ecode));
		while(sys_ecode) {
			sys_update();
		}

		//i am back to normal mode now :))))
		bsp_oled_show_logo();
	}
}

static int cmd_irt_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"irt exec +U5           run the specified instr\n"
		"irt read [max]         read output state queue\n"
		"irt poll               query nr of instr waiting in queue\n"
		"irt last               query the last excuted instr\n"
		"irt mode [[+]W4R]      query or set irt work mode('+'=>keep slot status)\n"
		"irt wait [mS]          query or set measure delay\n"
		"irt slot [1-16]        show slot status according to ping echo\n"
		"irt dump slot          query slot card relay status\n"
		"irt ping 1/0           enable/disable slot card ping detection\n"
		"irt vcmp 1/0           enable/disable dmm vcmp signal input\n"
	};

	if(argc == 1) {
		printf("%s", irt_instr_help);
		printf("==================mode==================\n");
		for(int i = 0; i < IRT_NR_OF_MODE; i ++) {
			printf("IRT_MODE_%02d: %s\n", i, irt_mode_names[i]);
		}
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_EXEC,
		CMD_READ,
		CMD_POLL,
		CMD_LAST,
		CMD_MODE,
		CMD_WAIT,
		CMD_SLOT,
		CMD_DUMP,
		CMD_PING,
		CMD_VCMP,
	};

	const char *cmd_list[] = {
		"exec",
		"read",
		"poll",
		"last",
		"mode",
		"wait",
		"slot",
		"dump",
		"ping",
		"vcmp",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_EXEC:
		emsg = CMD_ERR_ESYS;
		sys_verify(!sys_ecode);
		emsg = CMD_ERR_PARA;
		sys_verify(argc == 3);
		{
			__disable_interrupt();
			int ecode = irt_parse_all_to_queue(&irc_instr_q, argv[2]);
			__enable_interrupt();
			sys_verify(!ecode);
		}
		break;
	case CMD_POLL:
	  printf("<%+d, instrq{'size': %d, 'left': %d, 'qstate': %d}\n",
			buf_size(&irc_instr_q) / sizeof(irt_instr_t),
			buf_size(&irc_instr_q) / sizeof(irt_instr_t),
			buf_left(&irc_instr_q) / sizeof(irt_instr_t),
			buf_size(&irc_state_q)
		);
		return 0;
	case CMD_READ: {
			int n = 16;
			if(argc > 2) {
				sys_verify(sscanf(argv[2], "%d", &n) == 1);
				sys_verify(n >= 1);
			}

			uint8_t state = 0;
			int qsz = buf_size(&irc_state_q);
			n = (n > qsz) ? qsz : n;

			emsg = CMD_ERR_ESYS;
			sys_verify(!sys_ecode);

			printf("<+0, [");
			for(int i = 0; i < n; i ++) {
				buf_pop(&irc_state_q, &state, 1);
				if(i == (n - 1)) printf("%d", state);
				else printf("%d,", state);
			}
			printf("]\n");
		}
		return 0;
	case CMD_WAIT: {
			if(argc > 2) {
				int ms;
				sys_verify(sscanf(argv[2], "%d", &ms) == 1);
				sys_verify(ms >= 0);
				irc_measure_ms = ms;
				break;
			}
		}
		printf("<%+d, measure_ms\n", irc_measure_ms);
		return 0;
	case CMD_LAST: {
			char str[32] = "";
			irt_instr_print(str, &irc_instr_last);
			printf("<+%u, LAST_INSTR=0x%08X(%s)\n", irc_instr_last.code, irc_instr_last.word, str);
		}
		return 0;
	case CMD_MODE:
		if(argc > 2) {
			int mode, flag = 0;
			sys_verify(argc == 3);
			const char *mode_name = argv[2];
			if(mode_name[0] == '+') {
				/*added mode will not reset slot card relay matrix status
				during mode switching*/
				flag = IRT_MODE_FLAG_ADD;
				mode_name += 1;
			}
			mode = in_list_str(mode_name, irt_mode_names, IRT_NR_OF_MODE);
			sys_verify((mode > 0) && (mode < IRT_NR_OF_MODE));
			//emsg = CMD_ERR_CNDS_OF(instrq not empty);
			//sys_verify(buf_size(&irc_instr_q) == 0); /*instr_queue must be empty*/
			emsg = CMD_ERR_EXEC;
			sys_verify(!irc_mode(mode | flag));
			break;
		}
		printf("<%+d, IRT_MODE_%s\n", irt_mode, irt_mode_names[irt_mode]);
		return 0;
	case CMD_SLOT:
		if(argc > 2) {
			int slot;
			char str[32] = "";
			sys_verify(sscanf(argv[2], "%d", &slot) == 1);
			slot = IRT_SHIFT(slot);
			sys_verify((slot >= 0) && (slot < IRT_SLOT_MAX));
			irt_instr_print(str, &bsp_slot_echo[slot].last);
			printf("<%+d, {'mode': '%s', 'diag': %d, 'last_instr': '%s', 'emsg': 'E_%s'}\n",
				bsp_slot_echo[slot].ecode,
				irt_mode_names[bsp_slot_echo[slot].mode],
				bsp_slot_echo[slot].diag,
				str,
				sys_translate(bsp_slot_echo[slot].ecode)
			);
		}
		else {
			printf("<+0, {'lost': '0x%08X', 'fail': '0x%08X', 'diag': '0x%08X'}\n",
				bsp_slot_lost,
				bsp_slot_fail,
				bsp_slot_diag
			);
		}
		return 0;
	case CMD_DUMP: {
			unsigned slot;
			sys_verify(argc == 3);
			sys_verify(sscanf(argv[2], "%d", &slot) == 1);
			slot = IRT_SHIFT(slot);
			sys_verify(slot < IRT_SLOT_MAX);
			emsg = CMD_ERR_EXEC;
			sys_verify(!irc_dump(slot));
			irt_slot_dump(
				bsp_dump.sw_line,
				bsp_dump.sw_vbus,
				bsp_dump_image
			);
		}
		break;
	case CMD_PING: {
			int yes = 1;
			sys_verify(argc == 3);
			sys_verify(sscanf(argv[2], "%d", &yes) == 1);
			irc_ping_enable(yes);
		}
		break;
	case CMD_VCMP: {
			int yes = 1;
			sys_verify(argc == 3);
			sys_verify(sscanf(argv[2], "%d", &yes) == 1);
			irt_with_vcmp = yes ? 1 : 0;
		}
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_irt = {"irt", cmd_irt_func, "irt cmds"};
DECLARE_SHELL_CMD(cmd_irt)
