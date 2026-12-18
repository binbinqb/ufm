/* irt.h
*	miaofng@2021-07-06 initial version
*/
#ifndef __SLOT_H__
#define __SLOT_H__

#include "../hvt.h"
#include "../irt/irt_instr.h"
#include "../irt/irm.h"

#define SLOT_PING_MS (HVT_PING_MS << 1)

#define SLOT_COLS IRT_SLOT_COLS
#define SLOT_ROWS IRT_SLOT_ROWS

#define SLOT_LINE_IS_VALID(line) \
	(((line) >= 0) && ((line) < SLOT_ROWS))

//api @ slot_bsp.c
//extern const can_bus_t *bsp_can;
void bsp_init(void);
void bsp_update(void);

int bsp_can_config_update(void);
int bsp_can_send(const can_msg_t *msg);

void bsp_error(int ecode);
void bsp_error_clear(int ecode);

void bsp_wimg(void);
void bsp_reset_all(void);
void bsp_switch(int bus, int line, int yes);
int bsp_get_idx(void); //1~N
int bsp_mode(int mode);

//slot.c
extern int slot_nr; //1~N
extern irt_instr_t slot_instr_last;

void slot_on_can_rx_isr(const can_bus_t *, can_msg_t *);
//thread safe & log sys_ecode in case err
int slot_exec(irt_instr_t *instr);
int slot_mode(int mode);

#endif /*__SLOT_H__*/
