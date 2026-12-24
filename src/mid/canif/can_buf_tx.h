/**
 * @file    can_buf_tx.h
 * @brief   Static foreground-owned Classic CAN transmit queue.
 * @details Stores queued requests only; the CAN driver still decides when a
 *          frame is submitted. One foreground context is the only producer and
 *          consumer, so there are no timestamps and no atomics here. Whether a
 *          same-key periodic frame may be replaced, what counts as a drop and
 *          how driver results are reported stay in CanIf.
 * @par File type
 * CanIf internal interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-24
 */
#ifndef ULP_CAN_BUF_TX_H
#define ULP_CAN_BUF_TX_H

#include "ulp/can.h"
#include <stdbool.h>

#if CONFIG_CANIF_TX_QUEUE_SIZE < 1
#error CanIf requires positive TX queue length
#endif

/** @brief Result of adding a frame to the TX queue. */
typedef enum {
	CAN_TX_PUSH_APPENDED = 0, /**< Frame stored in a new tail slot. */
	CAN_TX_PUSH_REPLACED,     /**< Newest same-key periodic frame updated in place. */
	CAN_TX_PUSH_FULL,         /**< No free slot and no replaceable periodic frame. */
	CAN_TX_PUSH_INVALID       /**< Null queue or frame pointer. */
} can_tx_push_result_t;

/** @brief Pending TX requests for one channel; depth equals the configured capacity. */
typedef struct {
	can_msg_t frames[CONFIG_CANIF_TX_QUEUE_SIZE]; /**< Queued frames; fields are read only while the slot is pending. */
	bool latest[CONFIG_CANIF_TX_QUEUE_SIZE];      /**< True when the slot may be updated in place. */
	unsigned first;   /**< Oldest pending slot; only the foreground changes it. */
	unsigned pending; /**< Number of queued slots, 0 through CONFIG_CANIF_TX_QUEUE_SIZE. */
} can_tx_buf_t;

/** @brief Reset an empty queue; only call when no producer or consumer is active. */
void can_tx_init(can_tx_buf_t *buf);

/**
 * @brief Append one explicit (non-replaceable) request at the tail.
 * @param[in,out] buf Queue for this channel.
 * @param[in] msg Borrowed frame copied on success.
 * @return APPENDED on success, FULL when the queue is full, INVALID on null input.
 */
can_tx_push_result_t can_tx_push(can_tx_buf_t *buf, const can_msg_t *msg);

/**
 * @brief Update the newest same-key periodic frame, else append as periodic.
 * @details Key is ID, IDE and RTR. A same-key explicit request is a barrier:
 *          newer periodic values append behind it instead of replacing older
 *          values across it. DLC and payload do not take part in the key.
 * @param[in,out] buf Queue for this channel.
 * @param[in] msg Borrowed frame copied on success.
 * @return REPLACED when an existing slot changed in place, APPENDED when a new
 *         tail slot was used, FULL when neither was possible, INVALID on null input.
 */
can_tx_push_result_t can_tx_push_latest(can_tx_buf_t *buf, const can_msg_t *msg);

/**
 * @brief Borrow the oldest pending frame without removing it.
 * @return Pointer valid until the next push, pop or clear on this queue, or NULL
 *         when empty or @p buf is null.
 */
const can_msg_t *can_tx_peek(const can_tx_buf_t *buf);

/**
 * @brief Remove the oldest pending frame.
 * @return True when one frame was removed; false on empty or null input with
 *         the queue unchanged.
 */
bool can_tx_pop(can_tx_buf_t *buf);

/** @brief Drop every pending frame. @return Number of frames dropped; 0 on null input. */
unsigned can_tx_clear(can_tx_buf_t *buf);

/** @brief Queued frame count. @return 0 through the configured capacity, or 0 on null input. */
unsigned can_tx_count(const can_tx_buf_t *buf);

#endif /* ULP_CAN_BUF_TX_H */
