/*
 *  miaofng@2010-00-00 initial version
 *  miaofng@2021-07-01 port to ulp8 platform
 *  SOF(=0)|ID10-ID0|RTR|IDE|RB0|DLC3..0|DATA0..7|CRC(15bit)
 *  SOF(=0)|ID10-ID0|SRR|IDE|EID17..EID0|RTR|RB1|RB0|DLC3..0|DATA0..7|CRC(15bit)
 */

#ifndef __CAN_H_
#define __CAN_H_

#include <stdint.h>
#include "ulp/sys.h"

/*
IDE/RTR in CAN_ID are easy for cmd i/f
IDE/RTR in msg.ide/msg.rtr are easy for programmer
both method are supported!
*/
#define CAN_CID_IDE (1U << 31)     //set to force a eid, default = auto identify
#define CAN_CID_RTR (1U << 30)     //set to indicates rtr frame instead of data frame

#define CAN_MSK_SID 0x07FF      //match all 11bit sid
#define CAN_MSK_EID 0x1FFFFFFF  //match all 29bit eid
#define CAN_MSK_IDE (1U << 31)   //match IDE bit, set to allow sid or eid, default(0) allow both
#define CAN_MSK_RTR (1U << 30)   //match RTR bit, set to allow dat or rtr, default(0) allow both

typedef struct {
	uint32_t baud;
	uint32_t silent : 1;
	uint32_t loopback : 1;
} can_cfg_t;

typedef struct {
	uint32_t cid;
	uint32_t msk; //0->ignore current bit(allow)
} can_filter_t;

#define CAN_CFG_DEF { \
	.baud = 500000, \
	.silent = 0, \
	.loopback = 0, \
}

#if CONFIG_CPU_CVM0146 == 1
#include "ulp/can_frame.h"
typedef can_frame_t can_msg_t;
#else
typedef struct {
	uint32_t id; /*11bit/29bit*/
	uint32_t dlc : 4; /*0~8*/
	uint32_t ide : 1; //1->this is extended id(29bit)
	uint32_t rtr : 1; //1->this is remote transmission request

	/*for auto ack uds flow-control frame, to avoid the time
	interval between 1st frame and flow-ctrl frame too long
	in ethernet situation(>100mS)*/
	uint32_t uds : 1;
	uint32_t aaf : 1;
	uint32_t : 24;

	uint8_t data[8];

} can_msg_t;
#endif

/* 非阻塞发送。只有邮箱忙时允许保留队首，稍后再试。 */
enum {
	CAN_SEND_OK = 0,
	CAN_SEND_BUSY = -1,
	CAN_SEND_INVALID = -2,
	CAN_SEND_ERROR = -3
};

#if CONFIG_CPU_CVM0146 == 1
/*
 * CVM0146 FlexCAN extension (classic CAN only).
 *
 * Only visible for CONFIG_CPU_CVM0146, so other MCU ports keep the
 * original interface, struct layout and function table untouched.
 */
/* error confinement state, same encoding as FlexCAN ESR1[FLTCONF] */
typedef enum {
	CAN_NODE_ERROR_ACTIVE = 0,
	CAN_NODE_ERROR_PASSIVE = 1,
	CAN_NODE_BUS_OFF = 2,
} can_node_state_t;

/* can_status_t.events event bits */
#define CAN_ERR_BIT1		(1u << 0)
#define CAN_ERR_BIT0		(1u << 1)
#define CAN_ERR_ACK		(1u << 2)
#define CAN_ERR_CRC		(1u << 3)
#define CAN_ERR_FORM		(1u << 4)
#define CAN_ERR_STUFF		(1u << 5)
#define CAN_ERR_TX_WARN		(1u << 6)
#define CAN_ERR_RX_WARN		(1u << 7)
#define CAN_ERR_BUS_OFF		(1u << 8)
#define CAN_ERR_BUS_OFF_DONE	(1u << 9)
#define CAN_ERR_OVERFLOW	(1u << 10)

typedef struct {
	can_node_state_t state; /* error active / passive / bus off */
	uint8_t tec;            /* transmit error counter */
	uint8_t rec;            /* receive error counter */
	uint16_t events;        /* latched CAN_ERR_* bits */
	uint32_t bus_off_generation; /**< Observed Bus-Off batches modulo 2^32, independent of CLEAR_ERR. */
} can_status_t;
#endif

enum {
	CAN_IOCTL_FLUSH_TX0 = 0x10,
	CAN_IOCTL_FLUSH_TX1,
	CAN_IOCTL_FLUSH_TX2,
	CAN_IOCTL_FLUSH_TX  = 0x1f,

	CAN_IOCTL_FLUSH_RX0 = 0x20,
	CAN_IOCTL_FLUSH_RX1,
	CAN_IOCTL_FLUSH_RX2,
	CAN_IOCTL_FLUSH_RX  = 0x2f,

	/*send*/
	CAN_IOCTL_TX0 = 0x30,
	CAN_IOCTL_TX1,
	CAN_IOCTL_TX2,

	/*recv*/
	CAN_IOCTL_RX0 = 0x40,
	CAN_IOCTL_RX1,

	CAN_IOCTL_FILT_RX0 = 0x50,
	CAN_IOCTL_FILT_RX1,

	//set isr handler of rfifo 0/1
	CAN_IOCTL_ISR_RX0 = 0x60,
	CAN_IOCTL_ISR_RX1,
};

#if CONFIG_CPU_CVM0146 == 1
enum {
	CAN_IOCTL_ISR_ERR = 0x70,   /* arg: can_err_handler_t */
	CAN_IOCTL_CLEAR_ERR = 0x71, /* arg: none, clear latched events */
};
#endif

typedef struct {
	void (*init)(const can_cfg_t *cfg); //default filter = recv all
	int (*send)(const can_msg_t *msg); //non blocked, auto select tbuf0..2
	int (*recv)(can_msg_t *msg); //non blocked, auto search rbuf0..1
	int (*filt)(const can_filter_t *filter, int n); //only use rbuf0
	int (*ioctl)(int cmd, ...);

	//for low level register access
	const void *regs;

#if CONFIG_CPU_CVM0146 == 1
	/* CVM0146 FlexCAN extension */
	int (*status)(can_status_t *status); //fault confinement/counters/events
#endif
} can_bus_t;

typedef void (*can_rx_handler_t)(const can_bus_t *, can_msg_t *);
#if CONFIG_CPU_CVM0146 == 1
typedef void (*can_err_handler_t)(const can_bus_t *, const can_status_t *);
#endif

//helper routines
void can_msg_print(char *dst, const can_msg_t *msg);

extern const can_bus_t can0;
extern const can_bus_t can1;
extern const can_bus_t can2;
#if CONFIG_CPU_CVM0146 == 1
extern const can_bus_t can3;
#endif

extern const can_bus_t *can_cmd;

#endif /* __CAN_H_ */
