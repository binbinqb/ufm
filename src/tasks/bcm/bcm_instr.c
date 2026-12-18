/**
 *  2022-09-12 miaofng initial version
 */

#include <intrinsics.h>
#include <string.h>
#include "ulp/sys.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "bcm_instr.h"

/* instr examples:
P1 = P1-2 or P0-100
A1 = Y1 + ASENSE
K1 = Y1 + KSENSE
+Y1;+Y2  do not X before exec instr
X disconnect all include A/K sense and bus probe sw
*/

static char bcm_instr_line[32];
static const char *bcm_code_names = BCM_INSTR_CODE_NAMES;

int bcm_parse_code(char c)
{
	int code = BCM_CODE_INVALID;
	const char *searched = strchr(bcm_code_names, c);
	if(searched) {
		code = searched - bcm_code_names;
	}

	return code;
}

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

//str := "A0" or "A0-12;", will parse until '\0' or ';'
const char * bcm_instr_parse(const char *str, bcm_instr_t *result)
{
	int ecode = -1;
	unsigned from, tail;
	unsigned has_sub;
	bcm_instr_t instr = {
		.code = BCM_CODE_X,
		.dest = BCM_DEST_A,
		.empt = 1,
		.from = 0,
		.tail = BCM_INSTR_MAX,
	};

	sys_verify_ex(*str != ';', -1);

	//parse empty
	sys_verify_ex(*str, -2);
	if(*str == '+') {
		instr.empt = 0;
		str += 1;
	}

	//parse instr code
	instr.code = bcm_parse_code(*str ++);
	sys_verify_ex(instr.code != BCM_CODE_INVALID, -3);

	//process XI/XO
	if(*str == 'I') {
		instr.dest = BCM_DEST_I;
	}
	else if (*str == 'O') {
		instr.dest = BCM_DEST_O;
	}
	else {
		//parse from and tail
		has_sub = strchr_in_current_segment(str, '-') ? 1 : 0;
		if(has_sub) {
			sys_verify_ex(
				sscanf(str, "%d-%d", &from, &tail) == 2,
				-4
			);

			sys_verify_ex(
				(tail >= from) && (tail <= BCM_INSTR_MAX),
				-5
			);
			instr.from = from;
			instr.tail = tail;
		}
		else {
			int got = sscanf(str, "%d", &from);
			if(got == 1) {
				tail = from + 1;
				sys_verify_ex(
					(tail <= BCM_INSTR_MAX),
					-7
				);

				instr.from = from;
				instr.tail = tail;
			}
			else {
				//only cmd 'X' support without para
				if(instr.code != BCM_CODE_X)
					sys_verify_ex(0 == 1, -6);
			}
		}
	}
	//shift to next ';' or '\0'
	while((*str != ';') && (*str != '\0')) str ++;
	str += *str == ';' ? 1 : 0;
	result->word = instr.word;
	ecode = 0;
error:
	return ecode ? NULL : str;
}

int bcm_instr_check(const bcm_instr_t *instr)
{
	int ecode = -1;
	sys_verify(instr->code <  NR_OF_CODE);
	sys_verify(instr->tail >= instr->from);
	sys_verify(instr->tail <= BCM_INSTR_MAX);
	sys_verify(instr->dest <  NR_OF_DEST);
	ecode = 0;
error:
	return ecode;
}

const char *bcm_instr_print(const bcm_instr_t *instr)
{
	char *str = bcm_instr_line;
	sprintf(str, "INSTR_IS_INVALID(0x%08X)!", instr->word);
	if(!bcm_instr_check(instr)) {
		if(!instr->empt) *str ++ = '+';
		*str ++ = bcm_code_names[instr->code];
		if(instr->tail != instr->from + 1) sprintf(str, "%03d-%03d", instr->from, instr->tail);
		else sprintf(str, "%03d", instr->from);
	}
	return bcm_instr_line;
}
