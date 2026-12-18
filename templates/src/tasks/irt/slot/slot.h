/* irt.h
*	miaofng@2021-07-06 initial version
*/
#ifndef __SLOT_H__
#define __SLOT_H__

#include "../irt.h"

//set it to 0 for cmd debug purpose
#define SLOT_EXEC_IN_ISR 1

#define SLOT_INSTR_QSZ 32
#define SLOT_COLS IRT_SLOT_COLS
#define SLOT_ROWS IRT_SLOT_ROWS

#define SLOT_LINE_IS_VALID(line) \
	(((line) >= 0) && ((line) < SLOT_ROWS))

//api @ slot_bsp.c
void slot_bsp_init(void);
void slot_bsp_update(void);
void slot_bsp_wimg(void);
void slot_bsp_reset_all(void);
void slot_bsp_switch(int bus, int line, int yes);

void slot_bsp_error(int ecode);
int slot_bsp_mode(int mode);
void slot_bsp_request_error(int ecode); //thread safe
void slot_bsp_request_mode(int mode); //thread safe

//slot.c
typedef int (*slot_executor_t)(const irt_instr_t *);

extern int slot_nr;
extern irt_instr_t slot_instr_last;

void slot_instrq_flush(void);
int slot_instrq_add(const void *instr);
int slot_exec(irt_instr_t *instr);

#endif /*__SLOT_H__*/
