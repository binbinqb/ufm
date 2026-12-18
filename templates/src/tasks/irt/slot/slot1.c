/**
 *  irc_iq.c
 *  for new irc board core mcu
 *  2021-06-24 miaofng initial version
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include "ulp/nvm.h"
#include <string.h>
#include "common/bitops.h"
#include "common/circbuf.h"
#include "ulp/can.h"
#include "slot.h"
#include "intrinsics.h"
#include "ulp/led.h"

#define _dbg(x) if(0) {x;}

typedef int (*slot_executor_t)(const irt_instr_t *);
irt_instr_t slot_instr_last; //keeps last instr
int slot_nr;
slot_flags_t slot_flags;

int slot_on_status_change(void)
{
	if(slot_flags.lost) {
		//LED_EXT_R
		led_y(LED_EXT_R);
		led_n(LED_EXT_G);
	}
	else if(!slot_flags.idnt) {
		//LED_EXT_G
		led_y(LED_EXT_R);
		led_y(LED_EXT_G);
	}
	else if(sys_ecode) {
		//LED_EXT_R
		led_f(LED_EXT_R);
		led_n(LED_EXT_G);
	}
	else {
		//LED_EXT_G
		led_n(LED_EXT_R);
		led_y(LED_EXT_G);
	}
}

void slot_change_slot_nr(int slot)
{
	slot_nr = slot;
	slot_flags.idnt = slot ? 1 : 0;
	bsp_can_on_slot_nr_change();
}

/*
should be threadsafe!!!
led_r      ping_lost
led_ext_y  booting/not_identified(high priority)
led_ext_r  ping_lost/runtime error
led_ext_g  normal
*/
void slot_error(int ecode)
{
	sys_ecode = ecode;
	bsp_error(ecode);
	sys_alarm(0, slot_on_status_change);
}

//should be threadsafe!!!
int slot_mode(int next)
{
	int ecode = -1;
	irt_mode_t mode = IRT_MODE(next);
	sys_verify(mode < IRT_NR_OF_MODE);
	_dbg(printf("slot_mode: %s\n", irt_mode_names[mode]))

	irt_mode = mode;
	if(next & IRT_MODE_FLAG_ADD) {}
	else {
		bsp_reset_all();
		bsp_wimg();
	}

	//note: 'mode' cmd will clear sys_ecode!
	slot_error(IRT_E_OK);
	ecode = 0;
error:
	return ecode;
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
	if(instr->empt) bsp_wimg();
	return 0;
}

static int slot_switch(const irt_instr_t *instr)
{
	int ecode = -1;
	irt_instr_t instr_reset = {.code = IRT_CODE_X, .empt = 0};
	slot_executor_t executor;
	static slot_executor_t const executor_list[] = {
		slot_close_lines,
		slot_close_mx_rows,
		slot_close_mx_cols,
		slot_close_mx_vals,
		slot_close_mx_vals_of_row,
		slot_close_mx_vals_of_col,
	};

	if(instr->empt) {
		static const int diag_mode_list[] = {IRT_MODE_RPB, IRT_MODE_RMX, IRT_MODE_RX2};
		instr_reset.para = 1 << IRT_INSTR_BUS(instr);
		if(in_list_int(irt_mode, diag_mode_list, sizeof(diag_mode_list)/sizeof(diag_mode_list[0])) != NOT_IN_LIST) {
			instr_reset.para = 15;
		}
		sys_verify(!slot_open(&instr_reset));
	}

	sys_verify(instr->dest < IRT_NR_OF_DEST);
	executor = executor_list[instr->dest];
	sys_verify(!executor(instr));
	bsp_wimg();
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
		slot_open,   //IRT_CODE_X
		NULL,        //IRT_CODE_W
		irm_new,     //IRT_CODE_MX_NEW
		irm_add,     //IRT_CODE_MX_ADD
		irm_sel,     //IRT_CODE_MX_SEL
	};

	_dbg(
		char str[32];
		irt_instr_print(str, instr);
		printf("slot_exec: %s\n", str);
	)

	sys_verify(instr->code < NR_OF_CODE);
	executor = executor_list[instr->code];
	sys_verify(executor != NULL);

	sys_verify(!sys_ecode && slot_nr);
	sys_verify(!executor(instr));
	ecode = 0;
error:
	return ecode;
}

static void slot_init(void)
{
	slot_nr = 0;
	memset(&slot_flags, 0x00, sizeof(slot_flags));

	//force to use sys_emsg_list[] @irt.c
	sys_emsg = NULL;
	irm_init();

	slot_mode(IRT_MODE_OFF);
	slot_on_status_change();
}

static void slot_update(void)
{
	if(slot_flags.srst) {
		sys_reset();
	}
}

int main(void)
{
	sys_init();
	bsp_init();
	slot_init();
	while(1) {
		sys_update();
		bsp_update();
		slot_update();
	}
}

static int cmd_slot_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"slot exec +U5           exec the specified instr\n"
		"slot last               query the last excuted instr\n"
		"slot mode [W4R]         change slot card work mode\n"
	};

	if(argc == 1) {
		printf(usage);
		printf(irt_instr_help);
		printf("==================mode==================\n");
		for(int i = 0; i < IRT_NR_OF_MODE; i ++) {
			printf("IRT_MODE_%02d: %s\n", i, irt_mode_names[i]);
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
		emsg = CMD_ERR_ESYS;
		sys_verify(!sys_ecode);
		emsg = CMD_ERR_CNDS;
		sys_verify(slot_nr > 0);
		emsg = CMD_ERR_PARA;
		sys_verify(argc == 3);
		{
			sys_verify(!irt_parse(&slot_instr_last, argv[2]));
			sys_verify(!slot_exec(&slot_instr_last));
		}
		break;
	case CMD_LAST:
		{
			char str[32] = "";
			irt_instr_print(str, &slot_instr_last);
			printf("<+%u, LAST_INSTR=0x%08X(%s)\n", slot_instr_last.code, slot_instr_last.word, str);
		}
		return 0;
	case CMD_MODE:
		if(argc > 2) {
			int mode;
			sys_verify(argc == 3);
			mode = in_list_str(argv[2], irt_mode_names, IRT_NR_OF_MODE);
			emsg = CMD_ERR_CNDS;
			sys_verify(!slot_mode(mode));
			break;
		}
		printf("<%+d, IRT_MODE_%s\n", irt_mode, irt_mode_names[irt_mode]);
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_slot = {"slot", cmd_slot_func, "slot related cmds"};
DECLARE_SHELL_CMD(cmd_slot)
