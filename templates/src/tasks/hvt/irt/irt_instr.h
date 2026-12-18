/*
 *  irt_instr header file
 *  miaofng@2023-02-05 copied from irt project
 */

#ifndef __IRT_INSTR_H__
#define __IRT_INSTR_H__

/*note: bus is equal to code value*/
#define IRT_INSTR_BUS(instr) (instr->code)

//at most 16 opcodes
enum {
	IRT_CODE_A, /*bus 0*/
	IRT_CODE_B, /*bus 1*/
	IRT_CODE_U, /*bus 2*/
	IRT_CODE_G, /*bus 3*/
	IRT_CODE_H, /*bus-HV*/
	IRT_CODE_X, //+none or mask
	IRT_CODE_W, //+mS

	IRT_CODE_MX_NEW,
	IRT_CODE_MX_ADD,
	IRT_CODE_MX_SEL,

	NR_OF_CODE,
	IRT_CODE_INVALID,
};

enum {
	IRT_DEST_LINE, //A1, B2-3, +U4, +G5 ..
	IRT_DEST_MX_ROW, //AR1, AR1-2
	IRT_DEST_MX_COL, //AC1, AC1-2
	IRT_DEST_MX_VAL, //AV1, AV1-2
	IRT_DEST_MX_VAL_OF_ROW, //AR1.2, AR1.2-3
	IRT_DEST_MX_VAL_OF_COL, //AC1.2, AC1.2-3
	IRT_NR_OF_DEST,
	IRT_INVALID_DEST,
};

extern const char *const irt_dest_names[];
#define IRT_DEST_NAMES {"", "R", "C", "V", "R", "C"}

extern const char *irt_code_names;
#define IRT_CODE_NAMES "ABUGHXW"
extern const char * irt_bus_names;
#define IRT_BUS_NAMES "ABUGH"
extern const char * irt_instr_help;

typedef union {
	/*used by 1 operand instructions like:
	Wait, Mode*/
	struct {
		uint32_t code : 4;
		uint32_t empt : 1; //empty all before switch
		uint32_t dest : 3; //dest is line? or xx of matrix?
		uint32_t para : 24;
	};

	/*used by 2 operand instructions like:
	A5(=A5-5), AR5-7, AV1-100...*/
	struct {
		uint32_t : 8;
		uint32_t from : 12; //start row/col/idx number(0 ~ 4095)
		uint32_t tail : 12; //exclude
	} op2;

	/*used by 3 operand instructions like:
	AR3.5(=AR3.5-5), AR3.5-7*/
	struct {
		uint32_t : 8;
		uint32_t row_or_col : 8; //specified by code.FLAG_ROW/COL
		uint32_t from : 8; //start idx number
		uint32_t tail : 8; //exclude
	} op3;

	/*order slot card to crete the mx if not exist or not identify
	else select it for mx_add*/
	struct {
		uint32_t code: 4;
		uint32_t : 4;
		uint32_t idx : 8;
		uint32_t row : 8;
		uint32_t col : 8;
	} mx_new;

	/* select the matrix for later access
	and check the crc of the matrix
	*/
	struct {
		uint32_t code: 4;
		uint32_t crcy: 1; //crc is effective
		uint32_t : 3;
		uint32_t idx : 8;
		uint32_t crc : 16;
	} mx_sel;

	/* add the element of the matrix
	seq is a accumulator
	*/
	struct {
		uint32_t code: 4;
		uint32_t dual: 1; //arg1 effective
		uint32_t seq : 3;
		uint32_t arg0: 12;
		uint32_t arg1: 12;
	} mx_add;

	uint32_t word;
} irt_instr_t;

#include "common/circbuf.h"
/*parse the first instructions from str to 32bit binary format*/
int irt_instr_parse_all_to_queue(circbuf_t *q, const char *str);
int irt_instr_parse(irt_instr_t *result, const char *str);
const char* irt_instr_print(const irt_instr_t *instr);

#endif /* __IRT_INSTR_H__ */
