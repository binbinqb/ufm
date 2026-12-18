/*
 *  bcm_instr header file
 *  miaofng@2022-09-12 initial version
 */

#ifndef __BCM_INSTR_H__
#define __BCM_INSTR_H__

#define BCM_INSTR_CODE_NAMES "XPYOAKI"
enum {
	BCM_CODE_X, //disconnect all, X0;X5;X10-50;XI;XO
	BCM_CODE_P, //for probe use
	BCM_CODE_Y, //input or output without sense

	BCM_CODE_O, //output(without ASENSE/KSENSE)
	BCM_CODE_A, //output with ASENSE
	BCM_CODE_K, //output with KSENSE

	BCM_CODE_I, //input

	NR_OF_CODE,
	BCM_CODE_INVALID,
};

#define BCM_INSTR_MAX 4095

enum {
	BCM_DEST_A, //any io ch specified by [from, to)
	BCM_DEST_I, //all input ch(only used by instr X)
	BCM_DEST_O, //all output ch(only used by instr X)

	NR_OF_DEST,
};

typedef union {
	uint32_t word;
	struct {
		uint32_t from : 12; //[from, tail)
		uint32_t empt :  1; //empty all before switch
		uint32_t dest :  3; //not used yet

		uint32_t tail : 12;
		uint32_t code :  4;
	};
} bcm_instr_t;

int bcm_instr_check(const bcm_instr_t *instr);
const char *bcm_instr_parse(const char *str, bcm_instr_t *result); //return NULL when error
const char *bcm_instr_print(const bcm_instr_t *instr);

#endif /* __BCM_INSTR_H__ */
