/**
 * @file    can.h
 * @brief   Classic CAN controller interface and frame/filter contracts.
 * @details Controller-specific capacities and supported operations are defined
 *          by the selected driver. CVM0146 reserves up to 16 RX and 16 TX
 *          mailboxes per instance; CanIf owns its separate software queues.
 * @par File type
 * Platform driver interface.
 * @author  binbina <qingbinjia@qq.com> (UFM adaptation).
 */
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
 * Legacy direct-driver ID flags remain available for command interfaces and
 * filter keys. CanIf requires a pure identifier and separate IDE/RTR fields.
 * CVM0146 direct TX accepts the legacy IDE flag or infers IDE from ID > 0x7FF;
 * it rejects RTR in either representation. RX uses separate IDE/RTR fields.
 */
#define CAN_CID_IDE (1U << 31)     /**< @brief Legacy extended-ID flag and filter key bit. */
#define CAN_CID_RTR (1U << 30)     /**< @brief Legacy remote-frame flag and filter key bit. */

#define CAN_MSK_SID 0x07FF         /**< @brief Mask for all 11 standard identifier bits. */
#define CAN_MSK_EID 0x1FFFFFFF     /**< @brief Mask for all 29 extended identifier bits. */
#define CAN_MSK_IDE (1U << 31)     /**< @brief Compare IDE when set; ignore IDE when clear. */
#define CAN_MSK_RTR (1U << 30)     /**< @brief Compare RTR when set; ignore RTR when clear. */

/** @brief Controller startup configuration; baud is expressed in bit/s. */
typedef struct {
	uint32_t baud;
	uint32_t silent : 1;
	uint32_t loopback : 1;
#if CONFIG_CPU_CVM0146 == 1
	uint32_t sample_point : 14; /**< Target in 0.01 percent. Zero selects 75 percent. */
	uint32_t tx_mailboxes : 8;  /**< Shared slots from MB16. Zero selects 16. */
	uint32_t irq_priority : 8;  /**< Same priority for RX and errors. Zero uses system default. */
#endif
} can_cfg_t;

/** @brief Controller initialization results. A successful init still requires a status check. */
enum {
	CAN_INIT_OK = 0,
	CAN_INIT_INVALID = -1,
	CAN_INIT_CLOCK = -2,
	CAN_INIT_NO_RAM = -3,
	CAN_INIT_TIMING = -4,
	CAN_INIT_FREEZE = -5,
	CAN_INIT_UNFREEZE = -6
};

/** @brief Hardware acceptance filter; a mask bit of zero ignores that key bit. */
typedef struct {
	uint32_t cid;
	uint32_t msk;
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
#define CAN_ERR_OVERFLOW	(1u << 10) /**< ESR1 error overrun. */
#define CAN_ERR_RX_OVERRUN	(1u << 11) /**< RX mailbox CODE 6 observed, not a lost-frame count. */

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
	CAN_IOCTL_DISCARD_PENDING_RX = 0x44, /**< CAN0 前台服务并丢弃已到达的邮箱帧。 */
	CAN_IOCTL_RX0_STRICT = 0x43, /**< CAN0 轮询接收，0 成功，-1 无帧，-2 覆盖或不可用。 */
	CAN_IOCTL_DROP_BEFORE_TX0 = 0x42, /**< CAN0 前台专用，TX0 完成后过滤早到帧。顺序不确定返回负值。 */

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

	/* 仅 CAN0/1 受管 NM 台架前台使用，不带参数。冻结后仍须核对软件队列。 */
	CAN_IOCTL_FREEZE_IDLE = 0x80, /**< 请求冻结并核对邮箱，0 空闲，1 有活动，负值不确定。 */
	CAN_IOCTL_CHECK_FROZEN,       /**< 只读复核，返回值同上。 */
	CAN_IOCTL_RESUME,             /**< 退出冻结并等待就绪，0 成功，负值失败。 */
};
#endif

/**
 * @brief Controller operations; physical capacity and supported IOCTLs are driver-specific.
 * @note On CVM0146, init has no return value: status must succeed before the
 *       caller treats the controller as ready. A successful status read is not
 *       proof of a healthy bus or physical transmission.
 *       CVM0146 recv/filt and RX0/FILT_RX0/FLUSH_RX/FLUSH_RX0 reject an unready
 *       controller or an installed RX callback. A rejected read leaves the
 *       caller's frame unchanged. Register/unregister and foreground
 *       operations must be serialized; the ISR owns RX while registered.
 *       CVM0146 FLUSH_TX* succeeds only if every selected mailbox ends in
 *       CODE 0/8 (reusable). It does not prove physical cancellation or delivery.
 */
typedef struct {
	/** @brief Return CAN_INIT_OK or a negative CAN_INIT_* reason.
	 * Passing NULL invalidates callbacks and readiness, then returns CAN_INIT_INVALID.
	 * This software cleanup does not confirm a physical stop.
	 */
	int (*init)(const can_cfg_t *cfg);
	int (*send)(const can_msg_t *msg);  /**< Nonblocking submission to an available TX mailbox, not delivery. */
	int (*recv)(can_msg_t *msg);       /**< Nonblocking read from an available RX mailbox. */
	int (*filt)(const can_filter_t *filter, int n); /**< Configure hardware RX filters. */
	int (*ioctl)(int cmd, ...);        /**< Driver-specific operations. */

	const void *regs;                 /**< Debug register access; reads may consume hardware events. */

#if CONFIG_CPU_CVM0146 == 1
	/** @brief Sample confinement, TEC/REC, latched events and observed Bus-Off generation; 0 on success. */
	int (*status)(can_status_t *status);
	/** @brief Disable all RX mailboxes before callback registration. TX stays available. */
	int (*disable_rx)(void);
#endif
} can_bus_t;

/** @brief Borrow one received frame for the duration of the driver callback. */
typedef void (*can_rx_handler_t)(const can_bus_t *, can_msg_t *);
#if CONFIG_CPU_CVM0146 == 1
/** @brief Borrow the sampled error status for the duration of the error callback. */
typedef void (*can_err_handler_t)(const can_bus_t *, const can_status_t *);
#endif

/**
 * @brief Format one Classic CAN frame; NULL destination prints to the console.
 * @param[out] dst Caller-owned buffer of at least 64 bytes, or NULL.
 * @param[in]  msg Frame to format. NULL or DLC > 8 leaves an empty destination;
 *                 no console line is printed for invalid input.
 */
void can_msg_print(char *dst, const can_msg_t *msg);

extern const can_bus_t can0;
extern const can_bus_t can1;
extern const can_bus_t can2;
#if CONFIG_CPU_CVM0146 == 1
extern const can_bus_t can3;
#endif

extern const can_bus_t *can_cmd;

#endif /* __CAN_H_ */
