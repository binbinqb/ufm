/*
 *  common can header file for usb-hub-pd project
 *  miaofng@2023-03-06 initial version
 */

#ifndef __PDCAN_H__
#define __PDCAN_H__

#include <stdint.h>

#define CAN_BAUD 500000
#define CAN_PING_MS 1000
#define PING_TIMEOUT_MS 2300

enum {
	CAN_IDX_ALL, //!must be 0!
	CAN_IDX_1,   //pdtrap #1
	CAN_IDX_2,   //pdtrap #2
	CAN_IDX_3,   //pdtrap #3
	CAN_IDX_4,   //pdtrap #4
	CAN_IDX_5,   //pdtrap #5
	CAN_IDX_6,   //pdtrap #6
	CAN_IDX_AUX, //mcu on board
	CAN_IDX_IOX, //cmiox
	CAN_IDX_SIG, //cmsig
	NR_OF_CARDS,
	CAN_IDX_PLC = CAN_IDX_ALL,
};

//broadcase to all in case idx == CAN_IDX_ALL
#define CAN_ID_CMD(typ, idx)   (0x200 + ((typ) << 4) + ((idx) << 0))
#define CAN_ID_ACK(typ, idx)   (0x300 + ((typ) << 4) + ((idx) << 0))

#define CAN_MSK_IDX 0x00F
#define CAN_MSK_CMD 0x7F0

#define CAN_IDX(can_id) (can_id & CAN_MSK_IDX)
#define CAN_CMD(can_id) (can_id & CAN_MSK_CMD)

enum {
	CAN_REQ_PING,
	CAN_REQ_ESTP,
	CAN_REQ_CNSL,
	CAN_REQ_GPIO, //set gpio

	CAN_REQ_XALL,
	CAN_REQ_MODE,
	CAN_REQ_EXEC,
	CAN_REQ_TEST, //test(+sql_id)

	CAN_REQ_NAME, //auto report when lost->active
	CAN_REQ_UUID, //auto report when lost->active
	CAN_REQ_PCNT, //auto report probe counter when changed
	CAN_REQ_CAPW, //capture wave

	CAN_REQ_CNSL2,

	NR_OF_REQUEST,
};

#define CAN_CMD_PING CAN_ID_CMD(CAN_REQ_PING, CAN_IDX_ALL)
#define CAN_CMD_ESTP CAN_ID_CMD(CAN_REQ_ESTP, CAN_IDX_ALL)
#define CAN_CMD_CNSL CAN_ID_CMD(CAN_REQ_CNSL, CAN_IDX_ALL)
#define CAN_CMD_GPIO CAN_ID_CMD(CAN_REQ_GPIO, CAN_IDX_ALL)
#define CAN_CMD_XALL CAN_ID_CMD(CAN_REQ_XALL, CAN_IDX_ALL)
#define CAN_CMD_MODE CAN_ID_CMD(CAN_REQ_MODE, CAN_IDX_ALL)
#define CAN_CMD_EXEC CAN_ID_CMD(CAN_REQ_EXEC, CAN_IDX_ALL)
#define CAN_CMD_TEST CAN_ID_CMD(CAN_REQ_TEST, CAN_IDX_ALL)
#define CAN_CMD_NAME CAN_ID_CMD(CAN_REQ_NAME, CAN_IDX_ALL)
#define CAN_CMD_UUID CAN_ID_CMD(CAN_REQ_UUID, CAN_IDX_ALL)
#define CAN_CMD_CAPW CAN_ID_CMD(CAN_REQ_CAPW, CAN_IDX_ALL)

#define CAN_ACK_PING CAN_ID_ACK(CAN_REQ_PING, CAN_IDX_ALL)
#define CAN_ACK_CNSL CAN_ID_ACK(CAN_REQ_CNSL, CAN_IDX_ALL)
#define CAN_ACK_GPIO CAN_ID_ACK(CAN_REQ_GPIO, CAN_IDX_ALL)
#define CAN_ACK_NAME CAN_ID_ACK(CAN_REQ_NAME, CAN_IDX_ALL)
#define CAN_ACK_UUID CAN_ID_ACK(CAN_REQ_UUID, CAN_IDX_ALL)
#define CAN_ACK_PCNT CAN_ID_ACK(CAN_REQ_PCNT, CAN_IDX_ALL)

#define CAN_CMD_CNSL2 CAN_ID_CMD(CAN_REQ_CNSL2, CAN_IDX_ALL)
#define CAN_ACK_CNSL2 CAN_ID_ACK(CAN_REQ_CNSL2, CAN_IDX_ALL)

extern int can_idx;

//note: a can frame includes at most 8 gpio operations
typedef struct {
	uint8_t idx : 6; //gpio index, range: [0~63]
	uint8_t : 1;
	uint8_t yes : 1;
} can_cmd_gpio_t;

typedef struct {
	uint32_t sql_id;
} can_cmd_test_t;

typedef struct {
	uint8_t pmod : 6;
	uint8_t vlly : 1;
	uint8_t inpt[3];
} can_cmd_mode_t;

typedef struct {
	uint16_t depth;
	uint16_t dtms;
} can_cmd_capw_t;

typedef struct {
	int ecode; //sys_ecode
} can_ack_ping_t;

typedef struct {
	int pcnt; //probe counter
	int ccnt; //cable counter
} can_ack_pcnt_t;

typedef struct {
	uint32_t gpio;

	uint32_t has_warn : 1; //sw-wdt refresh timeout
	uint32_t estop    : 1;
	uint32_t test_ng  : 1;
	uint32_t test_end : 1;
} can_ack_gpio_t;

/*
//CAN_ID_RPT@slot
typedef struct {
	uint8_t diag : 1; //slot card DET pin is pulled down
	uint8_t :7;
	uint8_t mode; //IRT_MODE_XXX
	int16_t ecode; //sys_ecode @ slotx

	irt_instr_t last;
} pdtrap_rpt_t;
*/

#endif /* __PDCAN_H__ */
