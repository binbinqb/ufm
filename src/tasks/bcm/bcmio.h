/*
 *  bcmplc header file
 *  miaofng@2022-09-05 initial version
 */

#ifndef __BCMIO_H__
#define __BCMIO_H__

#include "bcm.h"
#include "bcm_instr.h"

#define BCM_PING_TIMEOUT_MS (BCM_PING_MS + BCM_PING_MS)

//for all bcmio use
#define CAN_ID_PING BCM_CAN_ID_PING //rx
#define CAN_ID_EXEC BCM_CAN_ID_EXEC //rx
#define CAN_ID_XALL BCM_CAN_ID_XALL
#define CAN_ID_ESTOP BCM_CAN_ID_ESTOP

//for all can slave use
#define CAN_ID_CFG BCM_CAN_ID_CFG(bcmio_idx) //rx
#define CAN_ID_RPT BCM_CAN_ID_RPT(bcmio_idx) //tx

//for can console
#define CAN_ID_CMD BCM_CAN_ID_CMD(bcmio_idx) //rx
#define CAN_ID_ACK BCM_CAN_ID_ACK(bcmio_idx) //tx

extern int bcmio_idx;
extern const int bsp_nr_of_row; //= nr_of_ch
extern const int bsp_nr_of_bus;
extern const can_bus_t *bsp_can;

#define BSP_IDX_ROW(row) (row)
#define BSP_IDX_BUS(bus) (bsp_nr_of_row + bus)
#define BSP_IDX_XSN(xsn) (bsp_nr_of_row + bsp_nr_of_bus + xsn)

//operate on a temp image, will take effect until bsp_execute()
void bsp_clear_all(void);
void bsp_clear_all_input(void);
void bsp_clear_all_output(void);
int bsp_switch(int idx, int yes);
void bsp_execute(void);

//get relay status
int bsp_get_row(int row);
int bsp_get_bus(int bus);
int bsp_get_xsn(int xsn);
int bsp_get_idx(void); //encoder switch status

int bsp_cfg_can(void);

void bsp_init(void);
void bsp_update(void);

#endif /* __BCMIO_H__ */
