/* irt.h
*	miaofng@2021-07-04 initial version
*/
#ifndef __IRC_H_
#define __IRC_H_

#include "ulp/can.h"
#include "irt.h"
#define IRC_INSTR_QSZ 4096

#define IRC_STATE_LVG 0x01
#define IRC_STATE_ISG 0x02
#define IRC_STATE_HVG 0x04

//glvars for debug purpose
extern irt_echo_t bsp_slot_echo[];
extern int bsp_slot_lost; //slot in lost status
extern int bsp_slot_fail; //slot in fail status
extern int bsp_slot_diag; //slot in diag status
extern irt_dump_t bsp_dump;
extern uint8_t bsp_dump_image[];

//bsp
extern const gpio_t gpio_LV_CTRL;
extern const gpio_t gpio_HV_CTRL;
extern const gpio_t gpio_IS_CTRL;
extern const gpio_t gpio_LV_GOOD;
extern const gpio_t gpio_HV_GOOD;
extern const gpio_t gpio_IS_GOOD;

void bsp_init(void);
void bsp_update(void);
void bsp_oled_show_logo(void);
void bsp_oled_show_error(int ecode, const char *emsg);
int bsp_can_send(const can_msg_t *msg);
int bsp_dmm_trig(int timeout_ms);
int bsp_dps_init(void);

//rut
void bsp_rut_init(void);
void bsp_rut_update(void);
int bsp_rut_mode(irt_mode_t mode);

//main
int mxc_switch(const irt_instr_t *instr);
void irc_update(void);

#endif /*__IRC_H_*/
