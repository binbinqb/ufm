/*
 *  hvtplc header file
 *  miaofng@2022-09-29 initial version
 */

#ifndef __HVTCTRL_H__
#define __HVTCTRL_H__

#include "hvt.h"
#include "ulp/can.h"
#include "ulp/pwm.h"
#include "ulp/uart.h"

#if CONFIG_LIB_LWIP == 1
#include "ulp/net.h"
#endif

#define IRC_HVRLY_NR 16
#define IRC_INSTR_QSZ 4096

#define IRC_STATE_LVG 0x01

typedef struct {
	uint32_t new_frame_slt : 1;
	uint32_t new_frame_aux : 1;
	uint32_t name_is_ready : 1;
	uint32_t name_from_plc : 1;
} hvt_flag_t;

typedef enum {
	HVT_STATE_INVALID,
	HVT_STATE_NORMAL,
	HVT_STATE_DEBUG,
	HVT_NR_OF_STATE,
} hvt_state_t;

#define HVT_STATE_NAMES { \
	"INVALID", \
	"NORMAL", \
	"DEBUG", \
}

extern hvt_flag_t hvt_flags;

//high voltage relay control
void bsp_rly_execute(void);
void bsp_rly_switch(int line, int yes);

void bsp_rly_reset_all(void);     //all hvx = 0, hvy = 0
void bsp_rly_pass_all(void);      //all hvx = 1, hvy = 0
void bsp_rly_block_all(void);     //all hvx = 0, hvy = *
void bsp_rly_cut_all(void);       //all hvx = *, hvy = 0

//bsp
int bsp_key_is_pressed(void);
void bsp_ehv_allow(int yes);
int bsp_dmm_trig(int timeout_ms);
int bsp_can_send(const can_msg_t *msg, int timeout_ms);
void bsp_init(void);
void bsp_update(void);

//rut
int hvt_rut_mode(hvt_mode_t mode);

//net
extern hvt_state_t hvt_state;
extern const char *const hvt_state_names[];

#define HVT_NET_SLOT_IS_VALID(slot) ((slot >= 1) && (slot <= 2))
int hvt_net_unit_get(void);
int hvt_net_unit_set(int slot);
void hvt_net_init(void);
void hvt_net_update(void);

//can
int hvt_can_send(const can_msg_t *msg, int timeout_ms);
void hvt_can_request(int can_id, ...);
int hvt_can_scan_cards_status(int *active_card_mask);
void hvt_can_init(void);
void hvt_can_update(void);

//glvars for debug purpose
extern int bsp_slot_lost; //slot in lost status
extern int bsp_slot_fail; //slot in fail status
extern int bsp_slot_diag; //slot in diag status

//core logic
void hvt_turn_off_all(void);
int hvt_switch_mode(int mode_with_prefix);

#endif /* __HVTCTRL_H__ */
