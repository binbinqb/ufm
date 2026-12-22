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
#include <string.h>
#include "common/circbuf.h"
#include "ulp/console.h"
#include "hvctrl.h"
#include "lwip/udp.h"
#include "common/compiler.h"

static const can_bus_t *bsp_can = &can1;
static char hvt_jig_name[9] = ""; //hvtctrl fetched it from jig
static circbuf_t hvt_data_fm_can; //shared by slt/plc
static can_msg_t hvt_msg_cmd;
static can_msg_t hvt_msg_rpts[NR_OF_CARDS];
static time_t hvt_rpt_timers[NR_OF_CARDS]; //for card lost detection

#define hvt_rpt_plc ((can_rpt_plc_t *)(hvt_msg_rpts[HVT_IDX_PLC].data))
#define hvt_rpt_jig ((can_rpt_plc_t *)(hvt_msg_rpts[HVT_IDX_JIG].data))

#define hvt_card_is_active(idx) \
	(hvt_rpt_timers[idx] && (time_left(hvt_rpt_timers[idx]) > 0))
#define hvt_plc_is_active() \
	hvt_card_is_active(HVT_IDX_PLC)
#define hvt_jig_is_active() \
	hvt_card_is_active(HVT_IDX_JIG)

void hvt_net_broadcast(void)
{
	int active, cards = hvt_can_scan_cards_status(&active);
	char plc_status[32] = "";
	char jig_status[32] = "";

	if(hvt_plc_is_active()) {
		sprintf(
			plc_status,
			"'0x%08X', '0x%08X'",
			hvt_rpt_plc->image[0],
			hvt_rpt_plc->image[1]
		);
	}

	if(hvt_jig_is_active()) {
		sprintf(
			jig_status,
			"'%08X', '%08X'",
			hvt_rpt_jig->image[0],
			hvt_rpt_jig->image[1]
		);
	}

	int bytes = sprintf(sys_line,
		"{"
			"'name':'%s', 'slot':%d, 'uuid':'%08X', 'state':'%s', 'estop':%d, "
			"'cards':%d, 'active':'%04X', 'plc':[%s], 'jig':[%s]"
		"}",

		hvt_can_get_jig_name(),
		hvt_net_unit_get(),
		sys_uuid(),
		hvt_state_names[hvt_state],
		(hvt_rpt_plc->estop || hvt_rpt_jig->estop) ? 1 : 0,
		cards,
		active,
		plc_status,
		jig_status
	);

	net_broadcast(sys_line, bytes);
}

#define hvt_can_send(...) \
	__hvt_can_send(COUNT_ARGS(__VA_ARGS__), __VA_ARGS__)

//0->loop forever
static int __hvt_can_send(int argc, ...)
{
	const can_msg_t *msg;
	va_list args;
	va_start(args, argc);

	msg = (const can_msg_t *) va_arg(args, const can_msg_t *);
	int timeout_ms = (argc > 1) ? va_arg(args, int) : 0;
	time_t deadline = time_get(timeout_ms);

	while(bsp_can->send(msg)) {
		//wait until timeout_ms expired
		if(timeout_ms > 0) {
			if(time_left(deadline) < 0)
				break;
		}

		//do not wait
		if(timeout_ms < 0)
			break;
	}

	va_end(args);
	return 0;
}

const char *hvt_can_get_jig_name(void)
{
	const char *name = "LOST";
	if(hvt_flags.name_is_ready)
		name = hvt_jig_name;
	return name;
}

int hvt_can_scan_cards_status(int *active_card_mask)
{
	int mask = 0;
	int nr_of_active_cards = 0;
	for(int i = 1; i < NR_OF_CARDS; i ++) {
		if(hvt_card_is_active(i)) {
			mask |= 1 << i;
			nr_of_active_cards ++;
		}
	}

	*active_card_mask = mask;
	return nr_of_active_cards;
}

static int hvt_can_on_estop(void)
{
	bsp_ehv_allow(0);
	hvt_turn_off_all();
	return 0;
}

void hvt_can_on_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	int slt = CAN_IDX(msg->id);
	int cmd = CAN_MSG(msg->id);

	switch(cmd) {
	case CAN_CMD_ESTP:
		sys_alarm(0, hvt_can_on_estop);
		break;
	case CAN_RPT_NAME:
		memset(hvt_jig_name, 0x00, sizeof(hvt_jig_name));
		memcpy(hvt_jig_name, msg->data, msg->dlc);
		hvt_flags.name_is_ready = 1;
		hvt_flags.name_from_plc = (slt == HVT_IDX_PLC) ? 1 : 0;
		break;
	case CAN_RPT_PING:
		sys_verify(msg->dlc == sizeof(can_rpt_slot_t));
		sys_verify(slt < NR_OF_CARDS);
		memcpy(&hvt_msg_rpts[slt], msg, sizeof(can_msg_t));
		hvt_rpt_timers[slt] = time_get(CAN_PING_TIMEOUT_MS);
		break;
	case CAN_RPT_CNSL:
		buf_push(&hvt_data_fm_can, msg->data, msg->dlc);
		break;

	default:
		sys_verify(1 == 0);
	}

error:
	return;
}

static void hvt_can_ping(int dest)
{
	hvt_msg_cmd.id  = CAN_CMD_PING | dest;
	hvt_msg_cmd.dlc = 0;
	hvt_can_send(&hvt_msg_cmd, -1);
}

void hvt_can_request(int can_id, ...)
{
	#define cmd_gpio ((can_cmd_gpio_t *)(hvt_msg_cmd.data))
	#define cmd_test ((can_cmd_test_t *)(hvt_msg_cmd.data))

	int ms = 0;
	va_list args;
	va_start(args, can_id);

	hvt_msg_cmd.id = can_id;
	hvt_msg_cmd.dlc = 0;

	int msg = CAN_MSG(can_id);
	switch(msg) {
	case CAN_CMD_NAME:
	case CAN_CMD_UUID:
		ms = -1;
		break;
	case CAN_CMD_GPIO:
		cmd_gpio->idx = va_arg(args, int);
		cmd_gpio->yes = va_arg(args, int);
		hvt_msg_cmd.dlc = sizeof(can_cmd_gpio_t);
		break;
	case CAN_CMD_MODE:
		hvt_msg_cmd.data[0] = (uint8_t) va_arg(args, int);
		hvt_msg_cmd.dlc = 1;
		break;
	case CAN_CMD_EXEC:
		{
			const irt_instr_t *instr = va_arg(args, const irt_instr_t *);
			memcpy(hvt_msg_cmd.data, instr, sizeof(irt_instr_t));
			hvt_msg_cmd.dlc = sizeof(irt_instr_t);
		}
		break;
	case CAN_CMD_TEST:
		cmd_test->sql_id = va_arg(args, int);
		hvt_msg_cmd.dlc = sizeof(can_cmd_test_t);
		break;
	default:
		sys_verify(1 == 0);
	}

	hvt_can_send(&hvt_msg_cmd, ms);
error:
	va_end(args);
}

static int hvt_can_on_tick(void)
{
	hvt_net_broadcast();
	hvt_can_ping(HVT_IDX_ANY);
	if(!hvt_flags.name_is_ready) hvt_can_request(CAN_CMD_NAME);
	return CAN_PING_MS;
}

static int hvt_can_forward_slot_cmds(int dest, const char *cmdline, int bytes)
{
	int ecode = -1;
	int left = bytes;
	int sent = 0;

	sys_verify((dest > HVT_IDX_ANY) && (dest < NR_OF_CARDS));
	hvt_msg_cmd.id = CAN_CMD_CNSL | dest;
	while(left > 0) {
		hvt_msg_cmd.dlc = (left > 8) ? 8 : left;
		memcpy(hvt_msg_cmd.data, &cmdline[sent], hvt_msg_cmd.dlc);
		hvt_can_send(&hvt_msg_cmd);

		left -= hvt_msg_cmd.dlc;
		sent += hvt_msg_cmd.dlc;
	}

	ecode = 0;
error:
	return ecode;
}

static int hvt_can_forward_plc_cmds(const char *cmdline, int bytes)
{
	return hvt_can_forward_slot_cmds(HVT_IDX_PLC, cmdline, bytes);
}

static int hvt_can_forward_jig_cmds(const char *cmdline, int bytes)
{
	return hvt_can_forward_slot_cmds(HVT_IDX_JIG, cmdline, bytes);
}

static int hvt_can_on_cnsl_rx_timeout(void)
{
	hvt_flags.new_frame_slt = 1;
	return 0;
}

static void hvt_can_dump_cnsl_resp(void)
{
	if(buf_size(&hvt_data_fm_can) == 0)
		return;

	//new frame process
	if(!shell_is_muted(NULL)) {
		if(hvt_flags.new_frame_slt) {
			hvt_flags.new_frame_slt = 0;
			printf("\n$");
		}
	}

	//show data
	while(buf_size(&hvt_data_fm_can) > 0) {
		sys_irq_state_t irq_state1 = sys_irq_save();
		int bytes = buf_pop(&hvt_data_fm_can, sys_line, sizeof(sys_line));
		sys_irq_restore(irq_state1);

		for(int i = 0; i < bytes; i ++) {
			console_putchar(sys_line[i]);
			if(sys_line[i] == '\n') {
				if(!shell_is_muted(NULL)) {
					printf("$");
				}
			}
		}
	}

	//config timer
	sys_alarm(10, hvt_can_on_cnsl_rx_timeout);
}

int bsp_cfg_can(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_CMD_ESTP, .msk = 0x7FF},
		{.cid = CAN_RPT_PING, .msk = 0x700},
	};

	return bsp_can->filt(filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

void hvt_can_init(void)
{
	memset(&hvt_msg_cmd, 0x00, sizeof(hvt_msg_cmd));
	memset(hvt_msg_rpts, 0x00, sizeof(hvt_msg_rpts));
	memset(hvt_rpt_timers, 0x00, sizeof(hvt_rpt_timers));

	/*test by cmd 'plc_GPIO LIST': when buf@hvt_data_fm_can=512,
	overflow occurs! changed it to 1024, problem solved
	*/
	buf_init(&hvt_data_fm_can, 1024);

	cmd_forward("@slot%d_", hvt_can_forward_slot_cmds);
	cmd_forward("@plc_"   , hvt_can_forward_plc_cmds);
	cmd_forward("@jig_"   , hvt_can_forward_jig_cmds);

	//GPIO_PinRemapConfig(GPIO_Remap1_CAN1, ENABLE);
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	bsp_cfg_can();

	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, hvt_can_on_rx_isr);
	sys_alarm(CAN_PING_MS, hvt_can_on_tick);
}

void hvt_can_update(void)
{
	hvt_can_dump_cnsl_resp();
	if(hvt_flags.name_is_ready) {
		if(hvt_flags.name_from_plc) {
			if(!hvt_plc_is_active()) {
				hvt_flags.name_is_ready = 0;
			}
		}
		else {
			if(!hvt_jig_is_active()) {
				hvt_flags.name_is_ready = 0;
			}
		}
	}
}

/*
static void hvt_dump_slt_rpt(void *line, hvslt_rpt_t *rpt)
{
#if CONFIG_HVCTRL_IRT == 1
	sprintf(line, "{'mode': '%s', 'diag': %d, 'last_instr': '%s', 'ecode':%d, 'emsg': 'E_%s'}\n",
		irt_mode_print(rpt->mode),
		rpt->diag,
		irt_instr_print(&rpt->last),
		rpt->ecode,
		sys_translate(rpt->ecode)
	);
#else
	sprintf(line, "{}");
#endif
}
*/
