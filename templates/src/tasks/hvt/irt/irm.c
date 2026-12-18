/**
 *  irm.c
 *  slot board matrix algo emulate
 *  2021-07-11 miaofng initial version
 *  2021-08-17 simplify it dueto slot needs it be thread safe
 *  2023-02-05 copied from irt project
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include <string.h>
#include "../hvt.h"
#include "irm.h"

#define THREAD_SAFE 1

static irm_matrix_t irm_matrix_list[IRT_MX_LIST_SZ];
irm_matrix_t *irm_matrix; //current selected matrix

#if THREAD_SAFE == 1
int16_t irm_matrix_data[2048];
#endif

void irm_init(void)
{
	memset(irm_matrix_list, 0x00, sizeof(irm_matrix_list));
	irm_matrix = NULL;
#if THREAD_SAFE == 1
	irm_matrix_list[0].data = &irm_matrix_data[0];
	irm_matrix_list[1].data = &irm_matrix_data[512];
	irm_matrix_list[2].data = &irm_matrix_data[1024];
	irm_matrix_list[3].data = &irm_matrix_data[1536];
#endif
}

int irm_new(const irt_instr_t *instr)
{
	int ecode = -1;
	irm_matrix_t *matrix;
	int matched = 1;
	sys_verify(instr->mx_new.idx < IRT_MX_LIST_SZ);
	matrix = &irm_matrix_list[instr->mx_new.idx];

	matched &= (matrix->nrow == instr->mx_new.row);
	matched &= (matrix->ncol == instr->mx_new.col);
	if(!matched) {
		matrix->nrow = instr->mx_new.row;
		matrix->ncol = instr->mx_new.col;
		matrix->size = matrix->nrow * matrix->ncol;
#if THREAD_SAFE == 1
		//data has been pre-allocated in case of thread-safe
#else
		if(matrix->data) sys_free(matrix->data);
		matrix->data = sys_malloc(matrix->nrow * matrix->ncol * sizeof(uint16_t));
		sys_verify(matrix->data != NULL);
#endif
	}

	matrix->crc = 0;
	matrix->fill = 0;
	memset(matrix->data, -1, matrix->size * sizeof(matrix->data[0]));
	irm_matrix = matrix;
	ecode = 0;

error:
	return ecode;
}

int irm_add(const irt_instr_t *instr)
{
	int ecode = -1;
	sys_verify(irm_matrix != NULL);
	sys_verify(irm_matrix->fill < irm_matrix->size);
	sys_verify(irm_matrix->data != NULL);
	sys_verify((irm_matrix->fill & 0x07) == instr->mx_add.seq);
	irm_matrix->data[irm_matrix->fill ++] = instr->mx_add.arg0;
	irm_matrix->crc += instr->mx_add.arg0 * irm_matrix->fill;
	if(instr->mx_add.dual) {
		irm_matrix->data[irm_matrix->fill ++] = instr->mx_add.arg1;
		irm_matrix->crc += instr->mx_add.arg1 * irm_matrix->fill;
	}
	ecode = 0;

error:
	return ecode;
}

int irm_sel(const irt_instr_t *instr)
{
	int ecode = -1;
	irm_matrix_t *matrix;
	sys_verify(instr->mx_sel.idx < IRT_MX_LIST_SZ);
	matrix = &irm_matrix_list[instr->mx_sel.idx];
	sys_verify(matrix->data != NULL);
	//sys_verify(matrix->fill == matrix->size);
	if(instr->mx_sel.crcy) {
		sys_verify(matrix->crc == instr->mx_sel.crc);
	}
	irm_matrix = matrix;
	ecode = 0;

error:
	return ecode;
}

static void irm_show(const irm_matrix_t *matrix)
{
	printf("matrix[%d][%d] = { //crc=0x%04X\n", matrix->nrow, matrix->ncol, matrix->crc);
	for(int row = -1; row < matrix->nrow; row ++) {
		printf("row#%02d: ", CMD_SHIFT(row));
		for(int col = 0; col < matrix->ncol; col ++) {
			if(row < 0) printf(" C#%02d ", CMD_SHIFT(col));
			else printf(" %4d,", CMD_SHIFT(matrix->data[row * matrix->ncol + col]) & 4095);
		}
		printf("\n");
	}
	printf("}\n");
}

static void irm_list(int idx)
{
	for(int i = 0; i < IRT_MX_LIST_SZ; i ++) {
		if((idx == -1) || (idx == i)) {
			printf("<+0, {'idx': %d,  'crc': '0x%04X', 'nrow': %d, 'ncol': %d}\n",
				CMD_SHIFT(i),
				irm_matrix_list[i].crc,
				irm_matrix_list[i].nrow,
				irm_matrix_list[i].ncol
			);
		}
	}
}

static int cmd_irm_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"irm show [1-4]      show current matrix detail\n"
		"irm list [1-4]      query the all matrix info\n"
	};

	if(argc == 1) {
		printf(usage);
		return 0;
	}

	enum {
		CMD_SHOW,
		CMD_LIST,
	};

	static const char *cmd_list[] = {
		"show",
		"list"
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_SHOW:
		sys_verify(argc <= 3);
		if(argc == 2) {
			if(irm_matrix == NULL) printf("<+0, irm_matrix=NULL\n");
			else irm_show(irm_matrix);
		}
		else {
			int idx;
			sys_verify(sscanf(argv[2], "%d", &idx) == 1);
			idx = IRT_SHIFT(idx);
			sys_verify((idx >= 0) && (idx < IRT_MX_LIST_SZ));
			irm_show(&irm_matrix_list[idx]);
		}
		return 0;
	case CMD_LIST:
		sys_verify(argc <= 3);
		{
			int idx = -1;
			if(argc == 3) {
				sys_verify(sscanf(argv[2], "%d", &idx) == 1);
				idx = IRT_SHIFT(idx);
			}
			irm_list(idx);
		}
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

static const cmd_t cmd_irm = {"irm", cmd_irm_func, "irm related cmds"};
DECLARE_SHELL_CMD(cmd_irm)
