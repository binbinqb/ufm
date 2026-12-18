/*
 *  bcmplc header file
 *  miaofng@2022-09-05 initial version
 */

#ifndef __BCMPLC_H__
#define __BCMPLC_H__

#include "bcm.h"
#include "ulp/can.h"

#define WITH_CAN_CFG 0

#define BCM_ULN2803_PROTECT_MS 100
#define BCM_PING_TIMEOUT_MS 3000
#define BCM_STATE_HOLD_MS 3000

#define CAN_ID_PING BCM_CAN_ID_PING //rx
#define CAN_ID_EXEC BCM_CAN_ID_EXEC //rx
#define CAN_ID_ESTOP BCM_CAN_ID_ESTOP //tx

#define CAN_ID_PASS BCM_CAN_ID_REQ(BCM_REQ_PASS)
#define CAN_ID_FAIL BCM_CAN_ID_REQ(BCM_REQ_FAIL)
#define CAN_ID_TEST BCM_CAN_ID_REQ(BCM_REQ_TEST)
#define CAN_ID_GPIO BCM_CAN_ID_REQ(BCM_REQ_GPIO)
#define CAN_ID_NAME BCM_CAN_ID_REQ(BCM_REQ_NAME)
#define CAN_ID_UUID BCM_CAN_ID_REQ(BCM_REQ_UUID)

#define CAN_ID_RPT  BCM_CAN_ID_RPT(BCM_IDX_PLC) //tx
#define CAN_ID_CMD  BCM_CAN_ID_CMD(BCM_IDX_PLC) //rx
#define CAN_ID_ACK  BCM_CAN_ID_ACK(BCM_IDX_PLC) //tx

typedef enum {
	BCM_STATE_INVALID, //power-on default

	/*host sw should switch the status from
	INIT to PASS/FAIL in case 'UE' exist*/
	BCM_STATE_INIT, //all on(white, for led check purpose)
	BCM_STATE_FAIL, //ry
	BCM_STATE_PASS, //gy
	BCM_STATE_BUSY, //yf

	//temporary exception state
	BCM_STATE_ESTP, //rf
	BCM_STATE_LOST, //rf, hardware fault(like rx ping timeout)
} bcm_state_t;

int bcm_switch_to_state(bcm_state_t new_state);

extern const can_bus_t *bsp_can;
extern uint32_t bsp_pressed;

int bsp_get_idx(void);
int bsp_get_gpio_all(void);
int bsp_get_gpio(int idx);
int bsp_set_gpio(int idx, int yes);

void bsp_init(void);
void bsp_update(void);

//remote control key RCx auto release mS, =0 to disable
extern uint16_t bcm_rcx_ms;

//CA+/- auto release mS, =0 to disable
extern uint16_t bcm_cax_ms;

//callback for virtual gpio 'FORCE_NG'
extern int bcm_on_set_FORCE_NG(int gpio, int yes);

void bcm_report_status(void);

#if CONFIG_PDIOX2BCMPLC == 1
int bsp_gpio_remap(int map_idx);

typedef enum {
	/*0-7*/
	BSP_GPI_X00,
	BSP_GPI_X01,
	BSP_GPI_X02,
	BSP_GPI_X03,
	BSP_GPI_X04,
	BSP_GPI_X05,
	BSP_GPI_X06,
	BSP_GPI_X07,

	/*8-15*/
	BSP_GPI_X10,
	BSP_GPI_X11,
	BSP_GPI_X12,
	BSP_GPI_X13,
	BSP_GPI_X14,
	BSP_GPI_X15,
	BSP_GPI_X16,
	BSP_GPI_X17,

	/*16-23*/
	BSP_GPO_Y00,
	BSP_GPO_Y01,
	BSP_GPO_Y02,
	BSP_GPO_Y03,
	BSP_GPO_Y04,
	BSP_GPO_Y05,
	BSP_GPO_Y06,
	BSP_GPO_Y07,

	/*24-31*/
	BSP_GPO_Y10,
	BSP_GPO_Y11,
	BSP_GPO_Y12,
	BSP_GPO_Y13,
	BSP_GPO_Y14,
	BSP_GPO_Y15,
	BSP_GPO_Y16,
	BSP_GPO_Y17,

	/*32-35 virtual gpio*/
	BSP_GPI_RFA, //rf test is allowed
	BSP_GPO_RFQ, //request rf test
	BSP_GPO_RPCNT, //press counter clear
	BSP_GPO_FNG, //force test ng
	BSP_GPO_LOCKED,
	BSP_GPO_UNDEF,

	BSP_NR_OF_GPIO,
	PCA_NR_OF_GPIO = BSP_GPI_RFA,

	//io binding for bcmplc
	BSP_GPI_UE     = BSP_GPI_X00,
	BSP_GPI_EMG    = BSP_GPI_X01,
	BSP_GPI_SPp    = BSP_GPI_X02,
	BSP_GPI_SPn    = BSP_GPI_X03,
	BSP_GPI_UG1    = BSP_GPI_X04, //tc only
	BSP_GPI_UG2    = BSP_GPI_X05, //tc only
	BSP_GPI_JOK    = BSP_GPI_X06, //tc only

	BSP_GPI_SAp    = BSP_GPI_X12, //tc only
	BSP_GPI_SAn    = BSP_GPI_X13, //tc only
	BSP_GPI_SG     = BSP_GPI_X14, //not used
	BSP_GPI_RB     = BSP_GPI_X15, //manu only
	BSP_GPI_SBL    = BSP_GPI_X16, //manu only
	BSP_GPI_SBR    = BSP_GPI_X17, //manu only

	BSP_GPO_CP     = BSP_GPO_Y00,
	BSP_GPO_ANT1   = BSP_GPO_Y01,
	BSP_GPO_ANT2   = BSP_GPO_Y02,
	BSP_GPO_ANT3   = BSP_GPO_Y03,
	BSP_GPO_ANT4   = BSP_GPO_Y04,
	BSP_GPO_ANT5   = BSP_GPO_Y05,
	BSP_GPO_CAp    = BSP_GPO_Y06, //tc only
	BSP_GPO_CAn    = BSP_GPO_Y07, //tc only

	BSP_GPO_RL     = BSP_GPO_Y10,
	BSP_GPO_GL     = BSP_GPO_Y11,
	BSP_GPO_YL     = BSP_GPO_Y12,
	BSP_GPO_RBL    = BSP_GPO_Y13, //manu only
	BSP_GPO_KEY1   = BSP_GPO_Y14,
	BSP_GPO_KEY2   = BSP_GPO_Y15,
	BSP_GPO_KEY3   = BSP_GPO_Y16,
	BSP_GPO_TBP    = BSP_GPO_Y17,
} bsp_gpio_t;
#endif

#endif /* __BCMPLC_H__ */
