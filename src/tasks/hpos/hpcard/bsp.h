/*
*	miaofng@2019 initial version
*   note:
*   1, nrf pinmap are handled by itsself
*/
#ifndef __HPCARD_BSP_H_
#define __HPCARD_BSP_H_

#include "ulp/sys.h"

#define CONFIG_WITH_CHRG	1
#define CONFIG_WITH_MEMS	1
#define CONFIG_WITH_NRF		1
#define CONFIG_WITH_NFC		1
#define CONFIG_WITH_WDG		1

void bsp_init(void);
void bsp_update(void);

/*note: G(reen), R(ed), F(lash), Y(es)
ALL OFF -> no power or vbat is low(card keep in sleep state)
GF -> nrf query(normal work indication)
GY -> alarm key in pressed state
RF -> warning state(such as ALARM/MOTIONLESS/FREE-FALL)
RY -> hardware fault or charging
*/
typedef enum {
	BSP_LED_SRC_NRF  = (1 << 0), //nrf query -> G flash(T=1S)
	BSP_LED_SRC_KEY  = (1 << 1), //alarm key pressed -> G on(until key released)
	BSP_LED_SRC_ALM  = (1 << 2), //alarm key pressed and hold -> R flash(on 100mS then auto clear)
	BSP_LED_SRC_MTL  = (1 << 3), //motionless -> R flash(on 100mS then auto clear)
	BSP_LED_SRC_FALL = (1 << 4), //freefall -> R on(until alarm key be pressed)
	BSP_LED_SRC_CHRG = (1 << 7), //charging -> R on(hard wired dueto VBAT maybe too low)
	BSP_LED_SRC_ALL = 0xFF,
} bsp_led_src_t;

void bsp_led(bsp_led_src_t req_src, char yes);

//chager process
char bsp_charger_exist(void); //return 1 when charging

//alarm key process
char bsp_alarm_get(void); //card is in alarm state
void bsp_alarm_clr(void); //alarm state exit

//card motionless detection
char bsp_motionless_get(void); //return 1 when card in motionless state
char bsp_freefall_get(void);

//nfc
void bsp_nfc_status_update(void);

//warning_process
void bsp_warn(void);
char bsp_warn_get(void);

int bsp_on_halt_enter(void);
void bsp_on_halt_exit(void);
#endif /*__HPCARD_BSP_H_*/

