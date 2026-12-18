/*
 *  common header file for hvt project
 *  miaofng@2022-09-05 initial version
 */

#ifndef __HVT_CAN_H__
#define __HVT_CAN_H__

#include "irt/irt_instr.h"
#include <stdint.h>

#define CAN_BAUD              500000
#define CAN_PING_MS           1000
#define CAN_PING_TIMEOUT_MS   1500

//support at most 32*2 low voltage points
enum {
	HVT_IDX_ANY,
	HVT_IDX_1,
	HVT_IDX_2,      //not exist
	HVT_IDX_3,      //not exist
	HVT_IDX_4,      //not exist
	HVT_IDX_5,      //not exist
	HVT_IDX_6,      //not exist
	HVT_IDX_7,      //not exist
	HVT_IDX_8,      //not exist
	HVT_IDX_PLC,    //plc_card@station
	HVT_IDX_JIG,    //plc_card@fixture
	NR_OF_CARDS,
};

#define HVT_IDX_IS_SLOT(idx) ((idx >= HVT_IDX_1) && (idx <= HVT_IDX_8))

#define CAN_IDX_MSK       (0x00F) //range: 00-15
#define CAN_IDX(can_id)   (can_id & CAN_IDX_MSK)

#define CAN_MSG_MASK       (0x7F0)
#define CAN_MSG(can_id)    (can_id & CAN_MSG_MASK)

//master tx
#define CAN_CMD_PING      (0x200)       //for all cards
#define CAN_CMD_ESTP      (0x210)
#define CAN_CMD_CNSL      (0x220)
#define CAN_CMD_GPIO      (0x230)       //set gpio
#define CAN_CMD_NAME      (0x240)       //please report fixture name asap
#define CAN_CMD_UUID      (0x250)       //please report fixture uuid asap
#define CAN_CMD_TEST      (0x260)       //test(+sql_id)
#define CAN_CMD_EXEC      (0x270)       //for all iox cards(exclude mxc)
#define CAN_CMD_XALL      (0x280)       //turn off all relays(real effect = ESTOP)
#define CAN_CMD_MODE      (0x290)       //change system work mode

//master rx
#define CAN_RPT_PING      (0x300)
#define CAN_RPT_ESTP      (0x310)
#define CAN_RPT_CNSL      (0x320)
#define CAN_RPT_GPIO      (0x330)       //generally used by plc card
#define CAN_RPT_NAME      (0x340)       //generally used by plc card
#define CAN_RPT_UUID      (0x350)

typedef struct {
	uint8_t idx : 6; //gpio index, range: [0~63]
	uint8_t jig : 1; //jig(=1) or plc(=0)?
	uint8_t yes : 1;
} can_cmd_gpio_t;

typedef struct {
	uint32_t sql_id;
} can_cmd_test_t;

//CAN_RPT_PING
typedef union {
	uint32_t image[2];                //gpio status
	struct {
		uint32_t gpio;
		uint32_t : 8;
		uint32_t pressed : 20;        //probe counter, max 100W

		uint32_t has_warn : 1;        //wdt timeout
		uint32_t estop    : 1;        //estop status
		uint32_t test_ng  : 1;
		uint32_t test_end : 1;
	};
} can_rpt_plc_t;

//CAN_RPT_PING
typedef struct {
	uint8_t diag : 1;                //slot card DET pin is pulled down
	uint8_t : 7;
	uint8_t mode;                    //IRT_MODE_XXX
	int16_t ecode;                   //sys_ecode @ slotx

	irt_instr_t last;
} can_rpt_slot_t;

#endif /* __HVT_CAN_H__ */
