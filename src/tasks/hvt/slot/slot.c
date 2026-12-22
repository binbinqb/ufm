/**
 *  irc_iq.c
 *  for new irc board core mcu
 *  2021-06-24 miaofng initial version
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "ulp/nvm.h"
#include <string.h>
#include "common/bitops.h"
#include "common/circbuf.h"
#include "ulp/can.h"
#include "slot.h"
#include "intrinsics.h"
#include "ulp/console.h"

#define _dbg(x) if(0) {x;}
typedef int (*slot_executor_t)(const irt_instr_t *);

int slot_nr = 0;
irt_instr_t slot_instr_last; //keeps last instr
static char slot_prompt[16];
static char slot_prefix[8];
static can_msg_t slot_rpt_cnsl; //for can cnsl use
static can_msg_t slot_rpt_ping; //for ping use
#define slot_rpt ((can_rpt_slot_t *)(slot_rpt_ping.data))
static struct {
	uint32_t lost : 1;
} slot_status;


static cnsl_can_t *slot_cnsl_can;

static void slot_wimg(void)
{
	sys_irq_state_t irq_state1 = sys_irq_save();
	bsp_wimg();
	sys_irq_restore(irq_state1);
}

/*note: pls use slot_error(HVT_E_OK) to clear all system errors
or slot_error_clear() to clear the specified error*/
static void slot_error(int ecode)
{
	int ecode_new = sys_ecode;
	switch(ecode) {
	case HVT_E_SLOT_LOST: //lowest priority
		if(!sys_ecode) ecode_new = ecode;
		break;
	case HVT_E_OK:
	default:
		break;
	}

	if(ecode_new != sys_ecode) {
		sys_ecode = ecode_new;
		bsp_error(sys_ecode);
	}
}

static void slot_error_clear(int ecode)
{
	int ecode_new = sys_ecode;
	if(sys_ecode == ecode) ecode_new = HVT_E_OK;
	if(ecode_new != sys_ecode) {
		sys_ecode = ecode_new;
		bsp_error(sys_ecode);
	}
}

static void slot_close(int bus, int line)
{
	int line_rel = line - (slot_nr - 1) * SLOT_ROWS;
	if(SLOT_LINE_IS_VALID(line_rel)) {
		_dbg(
			printf("%c%d\n",
				irt_bus_names[bus],
				CMD_SHIFT(line)
			);
		)
		bsp_switch(bus, line_rel, 1);
	}
}

static int slot_close_lines(const irt_instr_t *instr)
{
	int bus = IRT_INSTR_BUS(instr);
	int from = instr->op2.from;
	int tail = instr->op2.tail;
	for(int line = from; line < tail; line ++) {
		slot_close(bus, line);
	}
	return 0;
}

static int slot_close_mx_rows(const irt_instr_t *instr)
{
	int ecode = -1;
	int bus = IRT_INSTR_BUS(instr);
	int row_from = instr->op2.from;
	int row_tail = instr->op2.tail;
	sys_verify(irm_matrix != NULL);
	//sys_verify(irm_matrix->size == irm_matrix->fill);
	sys_verify(row_tail <= irm_matrix->nrow);

	for(int row = row_from; row < row_tail; row ++) {
		for(int col = 0; col < irm_matrix->ncol; col ++) {
			int line = irm_matrix->data[row * irm_matrix->ncol + col];
			slot_close(bus, line);
		}
	}

	ecode = 0;
error:
	return ecode;
}

static int slot_close_mx_cols(const irt_instr_t *instr)
{
	int ecode = -1;
	int bus = IRT_INSTR_BUS(instr);
	int col_from = instr->op2.from;
	int col_tail = instr->op2.tail;
	sys_verify(irm_matrix != NULL);
	//sys_verify(irm_matrix->size == irm_matrix->fill);
	sys_verify(col_tail <= irm_matrix->ncol);

	for(int col = col_from; col < col_tail; col ++) {
		for(int row = 0; row < irm_matrix->nrow; row ++) {
			int line = irm_matrix->data[row * irm_matrix->ncol + col];
			slot_close(bus, line);
		}
	}

	ecode = 0;
error:
	return ecode;
}

static int slot_close_mx_vals(const irt_instr_t *instr)
{
	int ecode = -1;
	int bus = IRT_INSTR_BUS(instr);
	int idx_from = instr->op2.from;
	int idx_tail = instr->op2.tail;
	sys_verify(irm_matrix != NULL);
	//sys_verify(irm_matrix->size == irm_matrix->fill);
	sys_verify(idx_tail <= irm_matrix->ncol * irm_matrix->nrow);

	for(int idx = idx_from; idx < idx_tail; idx ++) {
		int line = irm_matrix->data[idx];
		slot_close(bus, line);
	}

	ecode = 0;
error:
	return ecode;
}

static int slot_close_mx_vals_of_row(const irt_instr_t *instr)
{
	int ecode = -1;
	int bus = IRT_INSTR_BUS(instr);
	int col_from = instr->op3.from;
	int col_tail = instr->op3.tail;
	sys_verify(irm_matrix != NULL);
	//sys_verify(irm_matrix->size == irm_matrix->fill);
	sys_verify(col_tail <= irm_matrix->ncol);

	for(int col = col_from; col < col_tail; col ++) {
		int line = irm_matrix->data[instr->op3.row_or_col * irm_matrix->ncol + col];
		slot_close(bus, line);
	}

	ecode = 0;
error:
	return ecode;
}

static int slot_close_mx_vals_of_col(const irt_instr_t *instr)
{
	int ecode = -1;
	int bus = IRT_INSTR_BUS(instr);
	int row_from = instr->op3.from;
	int row_tail = instr->op3.tail;
	sys_verify(irm_matrix != NULL);
	//sys_verify(irm_matrix->size == irm_matrix->fill);
	sys_verify(row_tail <= irm_matrix->nrow);

	for(int row = row_from; row < row_tail; row ++) {
		int line = irm_matrix->data[row * irm_matrix->ncol + instr->op3.row_or_col];
		slot_close(bus, line);
	}

	ecode = 0;
error:
	return ecode;
}

static int slot_open(const irt_instr_t *instr)
{
	int bus_mask = instr->para;
	for(int bus = 0; bus < SLOT_COLS; bus ++) {
		if(bus_mask & (1 << bus)) {
			_dbg(
				printf("X%c\n", irt_bus_names[bus]);
			)
			for(int line = 0; line < SLOT_ROWS; line ++) {
				bsp_switch(bus, line, 0);
			}
		}
	}

	/*because '+X' is illegal, so instr->empt always 1
	so instruction with empt=0 is intended, then
	postpone wimg after slot_close_xxx() */
	if(instr->empt) slot_wimg();
	return 0;
}

static int slot_switch(const irt_instr_t *instr)
{
	int ecode = -1;
	irt_instr_t instr_reset = {.code = IRT_CODE_X, .empt = 0};
	slot_executor_t executor;
	static slot_executor_t const executor_list[] = {
		slot_close_lines,             //IRT_DEST_LINE
		slot_close_mx_rows,           //IRT_DEST_MX_ROW
		slot_close_mx_cols,           //IRT_DEST_MX_COL
		slot_close_mx_vals,           //IRT_DEST_MX_VAL
		slot_close_mx_vals_of_row,    //IRT_DEST_MX_VAL_OF_ROW
		slot_close_mx_vals_of_col,    //IRT_DEST_MX_VAL_OF_COL
	};

	if(instr->empt) {
		static const int probe_mode_list[] = {HVT_MODE_RPB, HVT_MODE_RMX};
		instr_reset.para = 1 << IRT_INSTR_BUS(instr);
		if(in_list_int(hvt_mode, probe_mode_list, sizeof(probe_mode_list)/sizeof(probe_mode_list[0])) != NOT_IN_LIST) {
			//probe mode? then should reset all relays not current bus only
			instr_reset.para = 15;
		}
		sys_verify(!slot_open(&instr_reset));
	}

	sys_verify(instr->dest < IRT_NR_OF_DEST);
	executor = executor_list[instr->dest];
	sys_verify(!executor(instr));
	slot_wimg();
	ecode = 0;
error:
	return ecode;
}

int slot_exec(irt_instr_t *instr)
{
	int ecode = -1;
	slot_executor_t executor;
	static slot_executor_t const executor_list[]  = {
		slot_switch, //IRT_CODE_A
		slot_switch, //IRT_CODE_B
		slot_switch, //IRT_CODE_U
		slot_switch, //IRT_CODE_G
		NULL,        //IRT_CODE_H
		slot_open,   //IRT_CODE_X
		NULL,        //IRT_CODE_W
		irm_new,     //IRT_CODE_MX_NEW
		irm_add,     //IRT_CODE_MX_ADD
		irm_sel,     //IRT_CODE_MX_SEL
	};

	_dbg(
		char str[32];
		irt_instr_print(instr);
		printf("slot_exec: %s\n", str);
	)

	sys_verify(hvt_mode != HVT_MODE_OFF);
	sys_verify(instr->code < NR_OF_CODE);
	executor = executor_list[instr->code];
	sys_verify(executor != NULL);
	sys_verify(!executor(instr));
	ecode = 0;
error:
	return ecode;
}

int slot_mode(int mode)
{
	if(bsp_mode(mode)) slot_error(HVT_E_SLOT_MODE);
	else slot_error(HVT_E_OK);
	return 0;
}

static void slot_report_status(void)
{
	sys_verify(!slot_status.lost);
	slot_rpt->diag  = 0;
	slot_rpt->mode  = hvt_mode;
	slot_rpt->ecode = sys_ecode;
	slot_rpt->last.word = slot_instr_last.word;

	slot_rpt_ping.id  = CAN_RPT_PING | slot_nr;
	slot_rpt_ping.dlc = sizeof(can_rpt_slot_t);
	bsp_can_send(&slot_rpt_ping);

error:
	return;
}

static int slot_on_update_idx(void)
{
	int idx = bsp_get_idx();
	sys_verify(idx != slot_nr);
	slot_nr = idx;
	bsp_can_config_update();

	//init glvars
	slot_rpt_cnsl.id = CAN_RPT_CNSL | slot_nr;
	slot_rpt_ping.id = CAN_RPT_PING | slot_nr;

	printf("\n");
	printf(ANSI_FONT_WARN);
	printf("%16s = %d\n", "slot_nr", slot_nr);
	printf("%16s = 0x%03X\n", "can_rpt_ping", slot_rpt_ping.id);
	printf("%16s = 0x%03X\n", "can_rpt_cnsl", slot_rpt_cnsl.id);
	printf(ANSI_FONT_DEF);

	sprintf(slot_prompt, "SLOT%d# ", slot_nr);
	sprintf(slot_prefix, "slot%d_" , slot_nr);
	shell_prompt(NULL, slot_prompt);
	cmd_opt_prefix(slot_prefix);
	slot_report_status();

error:
	return 0;
}

static int slot_on_ping_timeout(void);
static int slot_on_ping(void)
{
	slot_status.lost = 0;
	slot_report_status();
	slot_error_clear(HVT_E_SLOT_LOST);
	sys_alarm(CAN_PING_TIMEOUT_MS, slot_on_ping_timeout);
	return 0;
}

static int slot_on_ping_timeout(void)
{
	slot_status.lost = 1;
	slot_error(HVT_E_SLOT_LOST);
	return 0;
}

static int slot_on_cnsl_cmd(can_msg_t *msg)
{
	console_fifo_fill(
		&slot_cnsl_can->fifo,
		msg->data,
		msg->dlc
	);
	return 0;
}

static int slot_on_cnsl_ack(const void *data, int bytes)
{
	slot_rpt_cnsl.dlc = bytes;
	memcpy(slot_rpt_cnsl.data, data, bytes);
	bsp_can_send(&slot_rpt_cnsl);
	return 0;
}

void slot_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	int dest = CAN_IDX(msg->id);
	sys_verify(slot_nr > 0);
	if(dest) sys_verify(dest == slot_nr);

	switch(msg->id) {
	case CAN_CMD_PING:
		sys_alarm(0, slot_on_ping);
		break;
	case CAN_CMD_MODE:
		sys_verify(msg->dlc == 1);
		slot_mode(msg->data[0]);
		break;
	case CAN_CMD_EXEC: //only HVT_E_SLOT_LOST is allowed
		if(sys_ecode) sys_verify(sys_ecode == HVT_E_SLOT_LOST);
		sys_verify(msg->dlc == sizeof(irt_instr_t));
		slot_instr_last.word = *((uint32_t *) &msg->data[0]);
		slot_exec(&slot_instr_last);
		break;
	case CAN_CMD_XALL:
		slot_mode(HVT_MODE_OFF);
		break;

	default:
		sys_verify(msg->id == (CAN_CMD_CNSL | slot_nr));
		slot_on_cnsl_cmd(msg);
		break;
	}

error:
	return;
}

static void slot_init(void)
{
	irm_init();
	memset(&slot_rpt_cnsl, 0x00, sizeof(can_msg_t));
	memset(&slot_rpt_ping, 0x00, sizeof(can_msg_t));

	slot_cnsl_can = console_register_can(slot_on_cnsl_ack, "CAN");
	shell_register_can(slot_cnsl_can);

	slot_status.lost = 1;
	sys_alarm(500, slot_on_update_idx);
	sys_alarm(CAN_PING_TIMEOUT_MS, slot_on_ping_timeout);

	/*keep in error state until 'mode' cmd to clear this error*/
	slot_mode(HVT_MODE_OFF);
	slot_error(HVT_E_SLOT_INIT);
}

static void slot_update(void)
{
}

int main(void)
{
	sys_init();
	sys_emsg = NULL; //force to use sys_emsg_list[]
	bsp_init();
	slot_init();
	shell_mute(NULL);
	while(1) {
		sys_update();
		bsp_update();
		slot_update();
	}
}

static int cmd_hvt_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"hvt exec +U5           exec the specified instr(for debug only)\n"
		"hvt last               query the last excuted instr\n"
		"hvt mode [OFF]         change slot card work mode\n"
	};

	if(argc == 1) {
		printf(usage);
		printf(irt_instr_help);
		printf("==================mode==================\n");
		for(int i = 0; i < HVT_NR_OF_MODE; i ++) {
			printf("HVT_MODE_%02d: %s\n", i, hvt_mode_print((hvt_mode_t)i));
		}
		return 0;
	}

	enum {
		CMD_EXEC,
		CMD_LAST,
		CMD_MODE,
	};

	static const char *cmd_list[] = {
		"exec",
		"last",
		"mode",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_EXEC:
		sys_verify(argc == 3);
		{
			sys_verify(!irt_instr_parse(&slot_instr_last, argv[2]));
			emsg = CMD_ERR_CNDS;
			sys_verify(hvt_mode != HVT_MODE_OFF);
			emsg = CMD_ERR_EXEC;
			sys_verify(!slot_exec(&slot_instr_last));
		}
		break;
	case CMD_LAST:
		printf("<+0, LAST_INSTR=0x%08X(%s)\n",
			slot_instr_last.word,
			irt_instr_print(&slot_instr_last)
		);
		return 0;
	case CMD_MODE:
		if(argc > 2) {
			hvt_mode_t mode = hvt_mode_translate(argv[2]);
			sys_verify(mode != HVT_MODE_INVALID);
			bsp_mode(mode);
			break;
		}
		printf("<+0, HVT_MODE_%s\n",
			hvt_mode_print(hvt_mode)
		);
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_hvt) = {"hvt", cmd_hvt_func, "hvt related cmds"};
