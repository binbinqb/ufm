/**
 * @file canif.h
 * @brief Classic CAN routing, queues and controller status for the foreground.
 */
#ifndef ULP_CANIF_H
#define ULP_CANIF_H
#include "ulp/can.h"
#include <stdbool.h>

#if CONFIG_CANIF_RX_QUEUE_SIZE < 1 || CONFIG_CANIF_TX_QUEUE_SIZE < 1
#error CanIf requires positive queue lengths
#endif

typedef struct {
	unsigned first_new; /* 重新开启时，下一条新帧将写入的位置 */
	bool armed;
} canif_rx_fence_t;

typedef struct {
	unsigned channel;
	uint32_t cid, mask; /* CAN_MSK_IDE, CAN_MSK_RTR and identifier bits */
	/** @brief Dispatch a queued frame; received_ms is its ISR tick, with zero valid. */
	void (*receive)(unsigned channel, const can_msg_t *msg, uint32_t received_ms);
	canif_rx_fence_t *rx_fence; /* 可选，每条独立开关的路由各用一个 */
} canif_route_t;

typedef struct {
	const can_bus_t *bus;
	/* 仅报告已入队后驱动拒绝的帧。回调不得再入队。 */
	void (*tx_failed)(const can_msg_t *msg);
	can_msg_t rx[CONFIG_CANIF_RX_QUEUE_SIZE + 1];
	uint32_t rx_ms[CONFIG_CANIF_RX_QUEUE_SIZE + 1];
	can_msg_t tx[CONFIG_CANIF_TX_QUEUE_SIZE];
	bool tx_latest[CONFIG_CANIF_TX_QUEUE_SIZE];
	unsigned head, tail;     /* RX 中断写 head，前台读 tail */
	unsigned first, pending; /* TX 队首下标和待发数量 */
	unsigned submitted, tx_drop, tx_errors;
	/* 接收峰值由 ISR 写，其余由前台写。持续忙只统计驱动返回的 BUSY。 */
	volatile unsigned rx_peak;
	unsigned tx_peak;
	uint32_t busy_start_ms, busy_max_ms;
	bool tx_busy;
	uint8_t channel; /* 物理通道号，允许只启用 CAN0 和 CAN3 */
	bool bus_off;
	bool status_error;
	volatile unsigned received, rx_drop;
#if CONFIG_LIB_SHELL == 1 && CONFIG_CAN_CMD == 1
	can_rx_handler_t observer;
#endif
} canif_channel_t;

/* 按表顺序选择第一条匹配的路由。精确规则放在通配规则前。 */
/* 队列由产品静态分配。中断只写 RX，其他操作都在前台执行。 */
int canif_init(canif_channel_t *channels, unsigned count,
		const canif_route_t *routes, unsigned route_count);
canif_channel_t *canif_find(const can_bus_t *bus);
typedef enum {
	CANIF_TX_ACCEPTED = 0,
	CANIF_TX_BUSY = -1,
	CANIF_TX_OFFLINE = -2,
	CANIF_TX_INVALID = -3
} canif_tx_result_t;

/* ACCEPTED 只表示已进入软件队列。 */
canif_tx_result_t canif_send(unsigned channel, const can_msg_t *msg);
/* 仅覆盖同 ID、IDE、RTR 的周期帧，不能越过同类主动发送帧。 */
canif_tx_result_t canif_send_latest(unsigned channel, const can_msg_t *msg);
/* 前台调用。只让该路由跳过已入队的旧帧，其他路由仍能收到这些帧。 */
bool canif_rx_fence_arm(unsigned channel, canif_rx_fence_t *fence);
/* 先检查离线和状态读取错误，清除故障通道的待发队列。 */
void canif_status_run(void);
void canif_rx_run(void);
void canif_tx_run(void);
#endif
