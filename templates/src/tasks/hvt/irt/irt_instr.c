/**
 *  2023-02-05 miaofng copied from irt project
 */

#include <intrinsics.h>
#include <string.h>
#include "ulp/sys.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "../hvt.h"
#include "irt_instr.h"

const char *const irt_dest_names[] = IRT_DEST_NAMES;
const char *irt_code_names = IRT_CODE_NAMES;
const char *irt_bus_names = IRT_BUS_NAMES;
const char *irt_instr_help = {
	"==================instr==================\n"
	"format := [+]A[R/C/V][row_or_col.][from-]tail\n"
	"code := ABUGHXW\n"
	"A5; A5-6; B01-32       turn on the relay on bus A line 5(start from 1)\n"
	"+U3; +G4               '+' means do not clear bus before turn on\n"
	"AR1; AR1-2; BC3-5      A=matrix.row1, B=matrix.col3 and 4\n"
	"AR1.2-5                element 2,3,4 of matrix.row1\n"
	"X; X1; XA              turn off all relays on bus-A\n"
	"A1;A5:8                := A1;A5;A6;A7\n"
	"=================matrix=================\n"
	"MXN5X6[>1]             create new matrix1, size=5(row)x6(col)\n"
	"MXS1[?0x1234]          select matrix1, cksum=0x1234\n"
	"MXA[.1]+5,6,7,8...     add lines to matrix1, 1=seq\n"
};

static char irt_instr_line[64];
const char *irt_instr_print(const irt_instr_t *instr)
{
	char *str = irt_instr_line;
	char *result = "NONE";
	sys_verify(instr->word != 0);

	result = "???";
	switch(instr->code) {
	case IRT_CODE_A:
	case IRT_CODE_B:
	case IRT_CODE_U:
	case IRT_CODE_G:
	case IRT_CODE_H:
		{
			const char *sadd = instr->empt ? "" : "+";
			const char *dest = "?";
			if(instr->dest < IRT_NR_OF_DEST) {
				dest = irt_dest_names[instr->dest];
			}
			switch(instr->dest) {
			case IRT_DEST_MX_VAL_OF_ROW:
			case IRT_DEST_MX_VAL_OF_COL:
				sprintf(str, "%s%c%s%d.%d-%d",
					sadd,
					irt_code_names[instr->code],
					dest,
					CMD_SHIFT(instr->op3.row_or_col),
					CMD_SHIFT(instr->op3.from),
					CMD_SHIFT(instr->op3.tail)
				);
				break;
			default:
				sprintf(str, "%s%c%s%d-%d",
					sadd,
					irt_code_names[instr->code],
					dest,
					CMD_SHIFT(instr->op2.from),
					CMD_SHIFT(instr->op2.tail)
				);
			}
		}
		break;
	case IRT_CODE_X:
	case IRT_CODE_W:
		{
			sprintf(str, "%c%d",
				irt_code_names[instr->code],
				CMD_SHIFT(instr->para)
			);
		}
		break;
	case IRT_CODE_MX_NEW:
		sprintf(str, "MXN%dX%d>%d",
			instr->mx_new.row,
			instr->mx_new.col,
			CMD_SHIFT(instr->mx_new.idx)
		);
		break;
	case IRT_CODE_MX_SEL:
		if(instr->mx_sel.crcy) {
			sprintf(str, "MXS%d?0x%04X",
				CMD_SHIFT(instr->mx_sel.idx),
				instr->mx_sel.crc
			);
		}
		else {
			sprintf(str, "MXS%d",
				CMD_SHIFT(instr->mx_sel.idx)
			);
		}
		break;
	case IRT_CODE_MX_ADD:
			if(instr->mx_add.dual) {
				sprintf(str, "MXA.%d+%04d,%04d",
					CMD_SHIFT(instr->mx_add.seq),
					CMD_SHIFT(instr->mx_add.arg0),
					CMD_SHIFT(instr->mx_add.arg1)
				);
			}
			else {
				sprintf(str, "MXA.%d+%04d",
					CMD_SHIFT(instr->mx_add.seq),
					CMD_SHIFT(instr->mx_add.arg0)
				);
			}
		break;
	default:
		sys_verify(1 == 0);
	}

	result = str;
error:
	return result;
}

int irt_instr_parse_code(char c)
{
	int code = IRT_CODE_INVALID;
	const char *searched = strchr(irt_code_names, c);
	if(searched) {
		code = searched - irt_code_names;
	}
	return code;
}

/*
- instr format := [+]A[R/C/M][row_or_col.][from-]tail
A1, A10, A1-2
B2
+U3
AR1, AR1-2
BC1
AV1, AV1-2
AR1.2-5
*/
static const char *strchr_in_current_segment(const char *str, int to_search)
{
	const char *searched = NULL;
	for(int i = 0; str[i] != '\0'; i ++) {
		if(str[i] == ';') break;
		if(str[i] == to_search) {
			searched = str + i;
			break;
		}
	}

	return searched;
}

/*MXN5X6[>1]*/
static int irt_instr_parse_mx_new(irt_instr_t *result, const char *str)
{
	int ecode = -1;
	int args[3] = {0, 0, 1};
	sys_verify(*str ++ == 'M');
	sys_verify(*str ++ == 'X');
	sys_verify(*str ++ == 'N');
	sys_verify(sscanf(str, "%dX%d>%d", &args[0], &args[1], &args[2]) >= 2);
	sys_verify((args[0] > 0) && (args[0] <= IRT_MX_SIZE_MAX));
	sys_verify((args[1] > 0) && (args[1] <= IRT_MX_SIZE_MAX));
	sys_verify((args[2] > 0) && (args[2] <= IRT_MX_LIST_SZ));
	result->mx_new.code = IRT_CODE_MX_NEW;
	result->mx_new.idx  = IRT_SHIFT(args[2]);
	result->mx_new.row  = args[0];
	result->mx_new.col  = args[1];
	ecode = 0;
error:
	return ecode;
}

/*MXS1[?0x1234]*/
static int irt_instr_parse_mx_sel(irt_instr_t *result, const char *str)
{
	int ecode = -1;
	int n, args[2] = {0, 0};
	sys_verify(*str ++ == 'M');
	sys_verify(*str ++ == 'X');
	sys_verify(*str ++ == 'S');
	n = sscanf(str, "%d?%x", &args[0], &args[1]);
	sys_verify(n >= 1);
	sys_verify((args[0] > 0) && (args[0] <= IRT_MX_LIST_SZ));
	result->mx_sel.code = IRT_CODE_MX_SEL;
	result->mx_sel.crcy = (n > 1) ? 1 : 0;
	result->mx_sel.idx  = IRT_SHIFT(args[0]);
	result->mx_sel.crc  = args[1];
	ecode = 0;
error:
	return ecode;
}

/*MXA[.1]+1,5,6,7,8...*/
static int irt_instr_parse_mx_add(circbuf_t *q, const char *str)
{
	int ecode = -1;
	int seq = 1;
	int args[2] = {0, 0};
	irt_instr_t instr;
	sys_verify(*str ++ == 'M');
	sys_verify(*str ++ == 'X');
	sys_verify(*str ++ == 'A');
	if(*str == '.') {
		sys_verify(sscanf(str, ".%d+", &seq) == 1);
	}
	str = strchr_in_current_segment(str, '+');
	sys_verify(str != NULL);

	while(str != NULL) {
		int i;
		for(i = 0; (i < 2) && (str != NULL); i ++) {
			str ++; //skip '.' or ','
			sys_verify(sscanf(str, "%d", &args[i]) == 1);
			str = strchr_in_current_segment(str, ',');
		}
		instr.mx_add.code = IRT_CODE_MX_ADD;
		instr.mx_add.dual = (i > 1) ? 1 : 0;
		instr.mx_add.seq  = IRT_SHIFT(seq);
		instr.mx_add.arg0 = IRT_SHIFT(args[0]);
		instr.mx_add.arg1 = IRT_SHIFT(args[1]);
		sys_verify(buf_left(q) > sizeof(instr));
		buf_push(q, &instr, sizeof(irt_instr_t));
		seq += i;
	}

	ecode = 0;
error:
	return ecode;
}

/*
MXN5X6[>1]
MXS1[?0x1234]
MXA[.1]+1,5,6,7,8...
*/
static int irt_instr_parse_mx(irt_instr_t *result, const char *str)
{
	int ecode = -1;
	switch(str[2]) {
	case 'N':
		sys_verify(!irt_instr_parse_mx_new(result, str));
		break;
	case 'A':
		//sys_verify(!irt_instr_parse_mx_add(result, str));
		//break;
		return IRT_CODE_MX_ADD; //needs instr_queue
	case 'S':
		sys_verify(!irt_instr_parse_mx_sel(result, str));
		break;
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

int irt_instr_parse(irt_instr_t *result, const char *str)
{
	int ecode = -1;
	uint32_t operands[3];
	int noperand = 0;
	sys_assert(result != NULL);
	int dest = IRT_INVALID_DEST;
	int has_dot, has_sub, code;

	if(*str == 'M') {
		return irt_instr_parse_mx(result, str);
	}

	result->empt = 1;
	if(*str == '+') {
		result->empt = 0;
		str += 1;
	}

	//parse ABUGX ..
	code = irt_instr_parse_code(*str ++);
	sys_verify(code != IRT_CODE_INVALID);
	result->code = code;

	//parse dest type
	has_dot = strchr_in_current_segment(str, '.') ? 1 : 0;
	has_sub = strchr_in_current_segment(str, '-') ? 1 : 0;
	switch(*str) {
	case 'R':
		dest = IRT_DEST_MX_ROW;
		if(has_dot) dest = IRT_DEST_MX_VAL_OF_ROW;
		str += 1;
		break;
	case 'C':
		dest = IRT_DEST_MX_COL;
		if(has_dot) dest = IRT_DEST_MX_VAL_OF_COL;
		str += 1;
		break;
	case 'V':
		dest = IRT_DEST_MX_VAL;
		str += 1;
		break;
	default:
		if(code <= IRT_CODE_H) {
			dest = IRT_DEST_LINE;
		}
	}
	result->dest = dest;

	//parse operands
	if(has_dot) {
		if(has_sub) {
			sys_verify(sscanf(str, "V%d.%d-%d", &operands[2], &operands[0], &operands[1]) == 3);
			noperand = 3;
		}
		else {
			sys_verify(sscanf(str, "V%d.%d", &operands[2], &operands[0]) == 2);
			operands[1] = operands[0] + 1;
			noperand = 3;
		}
	}
	else {
		if(has_sub) {
			sys_verify(sscanf(str, "%d-%d", &operands[0], &operands[1]) == 2);
			noperand = 2;
		}
		else {
			noperand = sscanf(str, "%d", &operands[0]);
		}
	}

	switch(result->code) {
	case IRT_CODE_A:
	case IRT_CODE_B:
		if((dest == IRT_DEST_MX_VAL_OF_ROW) || ((dest == IRT_DEST_MX_VAL_OF_COL))) {
			sys_verify(noperand == 3);
			sys_verify(CMD_MXSZ_IS_VALID(operands[0]));
			sys_verify(CMD_MXSZ_IS_VALID(operands[1]));
			sys_verify(CMD_MXSZ_IS_VALID(operands[2]));
			result->op3.from = IRT_SHIFT(operands[0]);
			result->op3.tail = IRT_SHIFT(operands[1]);
			result->op3.row_or_col = IRT_SHIFT(operands[2]);
			sys_verify(result->op3.from != result->op3.tail);
			break;
		}
	case IRT_CODE_U:
	case IRT_CODE_G:
	case IRT_CODE_H:
		//handle 2 operands like: AR3 or AR3-5 or AV3-5
		sys_verify((1 <= noperand) && (noperand <= 2));
		if(noperand == 1) operands[1] = operands[0] + 1;
		if((dest == IRT_DEST_LINE) || (dest == IRT_DEST_MX_VAL)) {
			sys_verify(CMD_LINE_IS_VALID(operands[0]));
			sys_verify(CMD_LINE_IS_VALID(operands[1]));
		}
		else {
			sys_verify(CMD_MXSZ_IS_VALID(operands[0]));
			sys_verify(CMD_MXSZ_IS_VALID(operands[1]));
		}

		result->op2.from = IRT_SHIFT(operands[0]);
		result->op2.tail = IRT_SHIFT(operands[1]);
		sys_verify(result->op2.from != result->op2.tail);
		break;

	case IRT_CODE_X:
		sys_verify(noperand <= 1);
		if(noperand > 0) {
			result->para = operands[0];
			sys_verify((1 <= operands[0]) && (operands[0] <= 15));
		}
		else {
			result->para = 0x0f;
			if(*str) { //XA, XB, XU, XG
				const char *p = strchr(irt_bus_names, *str);
				if(p != NULL) {
					result->para = 1 << (p - irt_bus_names);
				}
			}
		}
		break;

	case IRT_CODE_W:
		sys_verify(noperand == 1);
		result->para = operands[0];
		break;

	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

/*
" B2:5" := "B2;B3;B4"
*/
int irt_instr_parse_scan(circbuf_t *q, const char *str)
{
	int ecode = -1;
	int from, tail;
	int code = irt_instr_parse_code(*str ++);
	irt_instr_t instr;
	sys_verify((code >= IRT_CODE_A) && (code <= IRT_CODE_G));
	sys_verify(sscanf(str, "%d:%d", &from, &tail) == 2);
	sys_verify(CMD_LINE_IS_VALID(from));
	sys_verify(CMD_LINE_IS_VALID(tail));
	sys_verify(tail > from);
	from = IRT_SHIFT(from);
	tail = IRT_SHIFT(tail);

	instr.code = code;
	instr.empt = 1;
	instr.dest = IRT_DEST_LINE;
	for(int i = from; i < tail; i ++) {
		instr.op2.from = i;
		instr.op2.tail = i + 1;
		sys_verify(buf_left(q) > sizeof(instr));
		buf_push(q, &instr, sizeof(instr));
	}
	ecode = 0;

error:
	return ecode;
}

int irt_instr_parse_all_to_queue(circbuf_t *q, const char *cmdline)
{
	int ecode = -1;
	irt_instr_t instr;
	circbuf_t qtemp;
	memcpy(&qtemp, q, sizeof(qtemp));
	while(cmdline != NULL) {
		//trim left space
		for(; *cmdline != '\0'; cmdline ++) {
			if((*cmdline == ' ') || (*cmdline == '\t') || (*cmdline == ';'))
				continue;
			else break;
		}

		//current segment length?
		const char *next = strchr(cmdline, ';');
		int n = next ? (next - cmdline) : strlen(cmdline);
		if(n > 0) {
			if(strchr_in_current_segment(cmdline, ':'))
				ecode = irt_instr_parse_scan(&qtemp, cmdline);
			else {
				ecode = irt_instr_parse(&instr, cmdline);
				if(!ecode) {
					sys_verify(buf_left(&qtemp) > sizeof(instr));
					buf_push(&qtemp, &instr, sizeof(irt_instr_t));
				}
				else {
					if(ecode == IRT_CODE_MX_ADD) {
						sys_verify(!irt_instr_parse_mx_add(&qtemp, cmdline));
					}
					else {
						sys_verify(1 == 0);
					}
				}
			}
		}

		cmdline = next;
	}

	memcpy(q, &qtemp, sizeof(qtemp));
	ecode = 0;
error:
	return ecode;
}
