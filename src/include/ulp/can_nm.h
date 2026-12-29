/**
 * @file    can_nm.h
 * @brief   Classic CAN NM, one foreground-owned instance per network.
 * @details Fixed eight-byte profile, node ID then CBV. No physical sleep control.
 * @par File type
 * Middleware interface.
 */
#ifndef ULP_CAN_NM_H
#define ULP_CAN_NM_H

#include <stdbool.h>
#include <stdint.h>
#include "ulp/can_frame.h"

typedef enum {
	CAN_NM_OFFLINE,
	CAN_NM_BUS_SLEEP,
	CAN_NM_REPEAT_MESSAGE,
	CAN_NM_NORMAL_OPERATION,
	CAN_NM_READY_SLEEP,
	CAN_NM_PREPARE_BUS_SLEEP
} can_nm_state_t;

typedef struct {
	uint32_t rx_id, tx_id;
	uint32_t cycle_ms, repeat_ms, quiet_ms, prepare_ms;
	uint8_t local_node, peer_node;
} can_nm_cfg_t;

typedef struct {
	const can_nm_cfg_t *cfg; /**< @brief 产品持有的只读配置，实例存活期间保持有效。 */
	can_nm_state_t state;
	uint32_t epoch, entered_ms, last_attempt_ms, received_ms;
	uint32_t rejected, enqueue_failed;
	bool pending, repeat_requested, immediate;
} can_nm_t;

/**
 * @brief 在前台绑定只读配置，成功后才能调用其余接口。
 * @param[out] nm 每个网络独占的状态，重新初始化会丢弃当前轮次。
 * @param[in] cfg 不复制配置，调用方须保证其内容和地址在使用期间不变。
 * @return 配置有效返回 true。失败时不修改原实例。
 */
bool can_nm_init(can_nm_t *nm, const can_nm_cfg_t *cfg);

/** @brief Before RX dispatch. Changing epoch also requires a fresh CanIf RX fence. */
void can_nm_link(can_nm_t *nm, bool available, uint32_t epoch, uint32_t now_ms);

/** @brief Foreground only. Pass the ISR timestamp from the exact channel route. */
void can_nm_receive(can_nm_t *nm, const can_frame_t *frame, uint32_t received_ms);

/**
 * @brief 接收分发后推进状态机，返回 true 时由前台立即尝试入队一帧。
 * @note out 为空时返回 false，保留待处理事件和发送计划。
 */
bool can_nm_run(can_nm_t *nm, uint32_t now_ms, bool requested, can_frame_t *out);

/** @brief Protocol hold only. Never use it as a local user request. */
bool can_nm_hold(const can_nm_t *nm);

#endif
