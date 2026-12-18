/*
 *  bcmplc header file
 *  miaofng@2022-09-29 initial version
 */

#ifndef __BCMCTRL_H__
#define __BCMCTRL_H__

#include "bcm.h"
#include "ulp/can.h"
#include "ulp/pwm.h"
#include "ulp/uart.h"

#if CONFIG_LIB_LWIP == 1
#include "ulp/net.h"
#endif

#define BSP_BAUD_DMM 115200
#define BSP_BAUD_DPS 115200
#define BSP_BAUD_ELD 115200

enum {
	BCM_DMM,
	BCM_DPS,
	BCM_ELD,
	NR_OF_INSTR,
	BCM_INSTR_INVALID,
};

#define BCM_INSTR_NAMES { \
	"DMM", \
	"DPS", \
	"ELD" \
}

/*RPT = UDP_2000*/
#define BCM_PORT_UDP_RPT    NET_PORT_ISPNET_UART
#define BCM_PORT_TCP_FWD(x) (BCM_PORT_UDP_RPT + 1 + x)
#define BCM_RPT_TIMEOUT_MS (BCM_PING_MS * 3)

#define CAN_ID_xRPT BCM_CAN_ID_RPT(0)
#define CAN_ID_xACK BCM_CAN_ID_ACK(0)
#define CAN_ID_xRET BCM_CAN_ID_ACK(0)
#define CAN_ID_NAME BCM_CAN_ID_RET(BCM_REQ_NAME)
#define CAN_ID_UUID BCM_CAN_ID_RET(BCM_REQ_UUID)

#define CAN_ID_PING BCM_CAN_ID_PING //tx
#define CAN_ID_EXEC BCM_CAN_ID_EXEC //tx

#define CAN_ID_ESTOP BCM_CAN_ID_ESTOP //tx

extern const pwm_bus_t  *bsp_pwm;
extern const can_bus_t  *bsp_can;
extern const uart_bus_t *bsp_aux;

extern const char * const bsp_instr_names[];
extern const uart_bus_t *const bsp_instr_list[];
#define bsp_dmm bsp_instr_list[BCM_DMM]
#define bsp_dps bsp_instr_list[BCM_DPS]
#define bsp_eld bsp_instr_list[BCM_ELD]

#define BSP_LOAD_IMAX (2.5/10/1.0)

void bsp_init(void);
void bsp_update(void);
int bsp_key_is_pressed(void);

int bcm_on_set_gpio_PROBEx(int gpio, int yes);
void bcm_turn_off_all(void);
#endif /* __BCMCTRL_H__ */
