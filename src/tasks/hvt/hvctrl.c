/**
 *  irc.c
 *  for new irc board core mcu
 *  2021-06-24 miaofng initial version
 *  2023-02-05 miaofng copied from irt project
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "shell/cmd.h"
#include "ulp/nvm.h"
#include "common/circbuf.h"
#include "ulp/can.h"
#include <string.h>

#include "hvctrl.h"
#include "irt/irt_instr.h"
#include "irt/irm.h"

circbuf_t hvt_instr_q;
static uint32_t hvt_instr_q_data[IRC_INSTR_QSZ];
irt_instr_t hvt_instr_last;
static can_msg_t hvt_can_txmsg;
hvt_flag_t hvt_flags;

/*max duration between vmcomp and trig pulse
0 to use trig only mode*/
static uint16_t hvt_vcmp_ms __nvm = 0;

/*default = 0, could be changed by instr - W*/
static int hvt_measure_ms;

void hvt_turn_off_all(void)
{
	hvt_can_request(CAN_CMD_XALL);
}

int hvt_switch_mode(int mode_with_prefix)
{
	int ecode = -1;
	sys_ecode = 0;
	hvt_mode_t mode = HVT_MODE(mode_with_prefix);
	buf_flush(&hvt_instr_q);

	//disable ehv
	bsp_ehv_allow(0);
	bsp_rly_pass_all();
	bsp_rly_execute();

	//rut = off
	hvt_rut_mode(HVT_MODE_OFF);
	sys_mdelay(HVT_RLY_MS);

	//change slot work mode
	hvt_can_request(CAN_CMD_MODE, mode_with_prefix);

	//rut = mode
	hvt_rut_mode(mode);

	//ehv&lv allow?
	if(hvt_mode_info_list[mode].has_hv) {
		bsp_rly_reset_all(); //ehv modes default = hv_rly_all_off
		bsp_rly_execute();
		bsp_ehv_allow(1);
	}

	sys_mdelay(HVT_RLY_MS);
	hvt_mode = mode;
	ecode = 0;
error:
	return ecode;
}

int hvt_switch(const irt_instr_t *instr)
{
	int ecode = 0;
	if(instr->code == IRT_CODE_H) {
		int from = instr->op2.from;
		int tail = instr->op2.tail;
		if(instr->empt) bsp_rly_cut_all();
		for(int line = from; line < tail; line ++) {
			bsp_rly_switch(line, 1);
		}
		bsp_rly_execute();
	}
	else {
		if(hvt_mode_info_list[hvt_mode].has_hv) {
			switch(instr->code) {
			case IRT_CODE_A:
			case IRT_CODE_B:
			case IRT_CODE_U:
			case IRT_CODE_G:
				{
					int from = instr->op2.from;
					int tail = instr->op2.tail;
					if(instr->empt) bsp_rly_block_all();
					for(int line = from; line < tail; line ++) {
						bsp_rly_switch(line, 0);
					}
					bsp_rly_execute();
				}
				break;
			default:
				break;
			}
		}
		hvt_can_request(CAN_CMD_EXEC, instr);
	}
	return ecode;
}

static void hvt_measure(void)
{
	sys_mdelay(hvt_measure_ms);

	//dmm handshake
	if(bsp_dmm_trig(hvt_vcmp_ms)) {
		sys_ecode = HVT_E_DMM;
	}
}

int hvt_exec(const irt_instr_t *instr)
{
	int ecode = -1;
	switch(instr->code) {
	case IRT_CODE_H:
		sys_verify(hvt_mode_info_list[hvt_mode].ehv2h);
		sys_verify(!hvt_switch(instr));
		break;
	case IRT_CODE_U:
	case IRT_CODE_G:
	case IRT_CODE_A:
		sys_verify(!hvt_switch(instr));
		sys_mdelay(HVT_RLY_MS);
		if(hvt_mode_info_list[hvt_mode].probe) {
			/*
			probe+ = probe pen
			probe- = A/B/U/G/H(through relay EHV2A@rut)
			*/
			hvt_measure();
		}
		break;
	case IRT_CODE_B:
		sys_verify(!hvt_switch(instr));
		sys_mdelay(HVT_RLY_MS);
		if(hvt_mode_info_list[hvt_mode].btrig) {
			hvt_measure();
		}
		break;
	case IRT_CODE_X:
		sys_verify(!hvt_switch(instr));
		sys_mdelay(HVT_RLY_MS);
		break;
	case IRT_CODE_W:
		sys_mdelay(instr->para);
		break;
	case IRT_CODE_MX_NEW:
		sys_verify(!hvt_switch(instr));
		sys_verify(!irm_new(instr));
		break;
	case IRT_CODE_MX_ADD:
		sys_verify(!irm_add(instr)); //local emulate first
		sys_verify(!hvt_switch(instr));
		break;
	case IRT_CODE_MX_SEL:
		sys_verify(!irm_sel(instr)); //local emulate first
		sys_verify(!hvt_switch(instr));
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

void hvt_init(void)
{
	sys_emsg = NULL; //force to use sys_emsg_list
	hvt_measure_ms = 0;
	memset(&hvt_can_txmsg, 0x00, sizeof(can_msg_t));

	hvt_instr_q.data = (char*) hvt_instr_q_data;
	hvt_instr_q.totalsize = sizeof(hvt_instr_q_data);
	buf_init(&hvt_instr_q, 0);

	irm_init();
	hvt_aux_init();
	hvt_can_init();
	hvt_net_init();
	hvt_switch_mode(HVT_MODE_OFF);
}

/*note: cmd '*RST' or 'irt mode xxx'
could bring back it to normal*/
void hvt_update(void)
{
	hvt_aux_update();
	hvt_can_update();
	hvt_net_update();

	int ecode = sys_ecode;
	sys_verify(!ecode);
	if(buf_pop(&hvt_instr_q, &hvt_instr_last, sizeof(irt_instr_t))) {
		ecode = HVT_E_INSTR;
		sys_verify(!hvt_exec(&hvt_instr_last));
	}

	ecode = HVT_E_OK;
error:
	if(ecode) sys_ecode = ecode;
	return;
}

int main(void)
{
	sys_init();
	bsp_init();
	hvt_init();
	__enable_interrupt();
	printf(ANSI_FONT_MAGENTA);
	printf("note: use prefix 'aux_/plc_/slot1_' to access slave mcu ..\n");
	printf("booted in %d mS\n", time_get(0));
	printf(ANSI_FONT_DEF);
	while(1) {
		sys_update();
		bsp_update();
		hvt_update();
	}
}

static int cmd_hvt_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"hvt info               show hvt state info\n"
		"hvt unit [1/2]         config hvt test unit #1 or #2\n"
		"hvt exec +U5           run the specified instr\n"
		"hvt poll               query nr of instr waiting in queue\n"
		"hvt last               query the last excuted instr\n"
		"hvt mode [[+]W4R]      query or set work mode('+'=>keep slot status)\n"
		"hvt wait [mS]          query or set measure delay\n"
		"hvt vcmp [mS]          query or set dmm vcmp timeout, 0=disable\n"
		"hvt scan               scan all cards active or not\n"
	};

	if(argc == 1) {
		printf("%s", irt_instr_help);
		printf("==================mode==================\n");
		for(int i = 0; i < HVT_NR_OF_MODE; i ++) {
			printf("HVT_MODE_%02d: %s\n", i, hvt_mode_print((hvt_mode_t) i));
		}
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_UNIT,
		CMD_EXEC,
		CMD_READ,
		CMD_POLL,
		CMD_LAST,
		CMD_MODE,
		CMD_WAIT,
		CMD_SLOT,
		CMD_PING,
		CMD_VCMP,
		CMD_SCAN,
	};

	const char *cmd_list[] = {
		"info",
		"unit",
		"exec",
		"read",
		"poll",
		"last",
		"mode",
		"wait",
		"slot",
		"ping",
		"vcmp",
		"scan",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_INFO:
		cmd_return("{'unit': %d, 'state':'%s'}",
			hvt_net_unit_get(),
			hvt_state_names[hvt_state]
		);
	case CMD_UNIT:
		sys_verify(argc > 2);
		{
			int unit;
			sys_verify(!xtoi(argv[2], &unit));
			sys_verify((unit >= 1) && (unit <= 4));
			emsg = CMD_ERR_EXEC;
			sys_verify(!hvt_net_unit_set(unit));
			nvm_save();
		}
		break;
	case CMD_EXEC:
		emsg = CMD_ERR_ESYS;
		sys_verify(!sys_ecode);
		emsg = CMD_ERR_PARA;
		sys_verify(argc == 3);
		{
			sys_irq_state_t irq_state1 = sys_irq_save();
			int ecode = irt_instr_parse_all_to_queue(&hvt_instr_q, argv[2]);
			sys_irq_restore(irq_state1);
			sys_verify(!ecode);
		}
		break;
	case CMD_POLL:
	  printf("<%+d, instrq{'size': %d, 'left': %d}\n",
			buf_size(&hvt_instr_q) / sizeof(irt_instr_t),
			buf_size(&hvt_instr_q) / sizeof(irt_instr_t),
			buf_left(&hvt_instr_q) / sizeof(irt_instr_t)
		);
		return 0;
	case CMD_WAIT: {
			if(argc > 2) {
				int ms;
				sys_verify(sscanf(argv[2], "%d", &ms) == 1);
				sys_verify(ms >= 0);
				hvt_measure_ms = ms;
				break;
			}
		}
		printf("<%+d, measure_ms\n", hvt_measure_ms);
		return 0;
	case CMD_LAST: {
			printf("<+%u, LAST_INSTR=0x%08X(%s)\n",
				hvt_instr_last.code,
				hvt_instr_last.word,
				irt_instr_print(&hvt_instr_last)
			);
		}
		return 0;
	case CMD_MODE:
		if(argc > 2) {
			int mode, flag = 0;
			sys_verify(argc == 3);
			const char *name = argv[2];
			if(name[0] == '+') {
				/*added mode will not reset slot card relay matrix status
				during mode switching, it is used when gft file want to:
				change current of IS or dmm bank or res low/upper limit ..*/
				flag = HVT_MODE_FLAG_ADD;
				name += 1;
			}
			mode = hvt_mode_translate(name);
			sys_verify(HVT_MODE_IS_VALID(mode));
			emsg = CMD_ERR_EXEC;
			sys_verify(!hvt_switch_mode(mode | flag));
			break;
		}
		printf("<%+d, HVT_MODE_%s\n",
			hvt_mode,
			hvt_mode_print(hvt_mode)
		);
		return 0;
	case CMD_VCMP:
		if(argc == 2) {
			cmd_return("{'vcmp': %d}", hvt_vcmp_ms);
		}
		else {
			int ms = 0;
			sys_verify(!xtoi(argv[2], &ms));
			sys_verify((ms >= 0) && (ms <= 1000));
			hvt_vcmp_ms = ms;
			nvm_save();
		}
		break;
	case CMD_SCAN:
		{
			int active, cards = hvt_can_scan_cards_status(&active);
			cmd_return("{'cards':%d, 'active':'%04X', 'plc':%d, 'jig':%d}",
				cards,
				active,
				(active & (1 << HVT_IDX_PLC)) ? 1 : 0,
				(active & (1 << HVT_IDX_JIG)) ? 1 : 0
			);
		}
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_hvt) = {"hvt", cmd_hvt_func, "hvt cmds"};
