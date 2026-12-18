/*
 *  common header file for bcm project
 *  miaofng@2022-09-05 initial version
 */

#ifndef __BCM_H__
#define __BCM_H__

#include <stdint.h>
#define BCM_CAN_BAUD 500000
#define BCM_PING_MS 1000

#define BCM_IDX_MSK 0x1F //range: 00-31
#define BCM_IDX(can_id) (can_id & BCM_IDX_MSK)

enum {
	BCM_IDX_0, //not allowed to use!!!
	BCM_IDX_1,
	BCM_IDX_2,
	BCM_IDX_3,
	BCM_IDX_4,
	BCM_IDX_5,
	BCM_IDX_6,
	BCM_IDX_MXC, //7 for bcmiox inside control box(used as matrix)
	BCM_IDX_PLC, //8 for bcmplc
	NR_OF_CARDS,
};

enum {
	BCM_REQ_TEST, //test(+sql_id)
	BCM_REQ_GPIO, //set gpio
	BCM_REQ_NAME, //please report fixture name asap
	BCM_REQ_UUID, //please report fixture uuid asap
	NR_OF_REQUEST,
};

//dnstream
#define BCM_CAN_ID_PING      (0x200)       //for all cards
#define BCM_CAN_ID_EXEC      (0x201)       //for all iox cards(exclude mxc)
#define BCM_CAN_ID_ESTOP     (0x202)
#define BCM_CAN_ID_XALL      (0x203)       //turn off all relays(real effect = ESTOP)
#define BCM_CAN_ID_REQ(typ)  (0x210 + typ) //msg type specific

//upstream
#define BCM_CAN_ID_RPT(idx)  (0x500 + idx) //board specific
#define BCM_CAN_ID_RET(typ)  (0x510 + typ) //msg type specific

//for can console purpose
#define BCM_CAN_ID_CMD(idx)  (0x600 + idx)
#define BCM_CAN_ID_ACK(idx)  (0x700 + idx)

typedef struct {
	uint32_t idx : 5; //gpio index, range: [0~31]
	uint32_t     : 26;
	uint32_t yes : 1;
} bcm_req_gpio_t;

typedef struct {
	uint32_t sql_id;
} bcm_req_test_t;

//BCM_CAN_ID_RPT@bcmplc
typedef struct {
	union {
		struct {
			uint32_t gpio : 28;

			uint32_t has_warn : 1; //sw-wdt refresh timeout
			uint32_t estop    : 1;
			uint32_t test_ng  : 1;
			uint32_t test_end : 1;
		};

		uint32_t image;
	};

	uint32_t pressed : 20; //probe counter, max 100W
	uint32_t slot: 4; //work station nr, range: 1-8
} bcmplc_rpt_t;

//BCM_CAN_ID_RPT@bcmio
typedef struct {
	uint32_t uuid; //for card idx duplicate error detection
	uint32_t nr_of_ch : 8; //max 255
	uint32_t nr_of_probe : 8; //max 255(=nr_of_ch + bus + misc)
} bcmiox_rpt_t;

#endif /* __BCM_H__ */
