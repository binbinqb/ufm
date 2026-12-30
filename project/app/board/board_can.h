/**
 * @file board_can.h
 * @brief Product-private physical CAN0 and ISO-TP transport binding.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOARD_CAN_H
#define UFM_BOARD_CAN_H

#include <stdbool.h>
#include <stdint.h>
#include "isotp.h"

#define BOARD_CAN_RX_PDU_LIMIT (258U) /**< SID, sequence and up to 256 application bytes. */

/** @brief Start CAN0 and populate the caller-owned transport parameters; does not initialize a link. */
bool board_can_open(IsoTp_Params *params);
/** @brief Observe CAN link continuity; discard old RX on observed Bus-Off or outage. */
bool board_can_ready(void);
/** @brief Deliver received physical data frames to the sole caller-owned ISO-TP instance. */
void board_can_poll_rx(IsoTpType *link);
/** @brief Discard pending hardware RX without feeding ISO-TP during a job. */
bool board_can_discard_rx(void);

/** @brief 检查本次 TX0，返回 ISO-TP 结果。APP 单次查询，Boot 最多等待剩余时限。 */
int8_t board_can_confirm_tx(bool pending, uint32_t remaining_ms);
#endif
