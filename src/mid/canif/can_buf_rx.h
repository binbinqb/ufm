/**
 * @file    can_buf_rx.h
 * @brief   Static Classic CAN receive queue shared by one ISR and the foreground.
 * @details CanIf owns the clock, frame validation, drop counters and per-route fences.
 *          This queue owns the frame slots, arrival times and ring positions. TX
 *          holds queued requests without timestamps and has separate storage in
 *          can_buf_tx.h.
 * @par File type
 * CanIf internal interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */
#ifndef ULP_CAN_BUF_RX_H
#define ULP_CAN_BUF_RX_H

#include "ulp/can.h"
#include <limits.h>
#include <stdbool.h>

#if CONFIG_CANIF_RX_QUEUE_SIZE < 1 || CONFIG_CANIF_RX_QUEUE_SIZE >= UINT_MAX
#error CanIf requires an RX capacity with a representable spare slot
#endif

#define CAN_RX_SLOTS (CONFIG_CANIF_RX_QUEUE_SIZE + 1U) /**< @brief Physical slots including the empty/full sentinel. */

/** @brief Capacity is RX slots minus one; each port embeds one queue. */
typedef struct {
	can_msg_t frames[CAN_RX_SLOTS];
	uint32_t arrival_ms[CAN_RX_SLOTS];
	unsigned head; /**< @brief Next write slot; the ISR is its only writer. */
	unsigned tail; /**< @brief Next read slot; the foreground is its only writer. */
} can_rx_buf_t;

/** @brief Reset an idle queue before enabling its producer; unused slots need no clearing. */
void can_rx_init(can_rx_buf_t *buf);

/**
 * @brief ISR: enqueue a complete frame with its capture time.
 * @param[in,out] buf Queue for this controller.
 * @param[in] msg Borrowed, already validated frame; copied on success.
 * @param[in] received_ms Raw tick at the ISR, including zero.
 * @return Observed depth (1..capacity), or zero if full or either pointer is null.
 */
unsigned can_rx_push(can_rx_buf_t *buf, const can_msg_t *msg, uint32_t received_ms);

/**
 * @brief Foreground: consume one frame and release its slot.
 * @param[in,out] buf Queue for this controller.
 * @param[out] msg Caller-owned frame copy.
 * @param[out] received_ms Paired ISR tick.
 * @param[out] slot Physical slot before release, for comparison with a route fence.
 * @return True on success. Empty or null input leaves all outputs unchanged.
 */
bool can_rx_pop(can_rx_buf_t *buf, can_msg_t *msg, uint32_t *received_ms, unsigned *slot);

/** @brief Foreground: snapshot the next write position of a non-null queue, not a frame count. */
unsigned can_rx_position(const can_rx_buf_t *buf);

#endif /* ULP_CAN_BUF_RX_H */
