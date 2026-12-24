/**
 * @file    can_buf_tx.c
 * @brief   Store pending Classic CAN requests for one foreground-owned channel.
 * @details Frames are queued as requests, not as received facts: no arrival
 *          time is stored and only the newest periodic value may replace an
 *          older one. A full queue never overwrites an explicit request.
 * @par File type
 * CanIf internal implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-24
 */

/*
 * canif_init        -> can_tx_init
 * canif_send        -> can_tx_push          append an explicit request
 * canif_send_latest -> can_tx_push_latest   replace newest same-key periodic or append
 * canif_tx_run      -> can_tx_peek -> bus->send -> can_tx_pop (or copy, pop, notify)
 * canif_status_run  -> can_tx_clear         drop unsubmitted requests while offline
 *
 * Example (capacity 4):
 *   [0: A periodic] [1: A explicit] [2: A periodic] [3: free]
 *                       ^ barrier stops a new A value from updating slot 0;
 *                         slot 2 is after the barrier and may be replaced.
 */
#include "can_buf_tx.h"

/** @brief Advance a physical slot, wrapping after the last index. */
static unsigned next_slot(unsigned slot)
{
	if (slot + 1U == CONFIG_CANIF_TX_QUEUE_SIZE)
		return 0;
	return slot + 1U;
}

/** @brief Same wire identity: ID, IDE and RTR must all match. */
static bool same_key(const can_msg_t *queued, const can_msg_t *msg)
{
	if (queued->id != msg->id)
		return false;
	if (queued->ide != msg->ide)
		return false;
	if (queued->rtr != msg->rtr)
		return false;
	return true;
}

void can_tx_init(can_tx_buf_t *buf)
{
	if (buf == NULL)
		return;
	buf->first = 0;
	buf->pending = 0;
}

can_tx_push_result_t can_tx_push(can_tx_buf_t *buf, const can_msg_t *msg)
{
	if (buf == NULL || msg == NULL)
		return CAN_TX_PUSH_INVALID;
	if (buf->pending == CONFIG_CANIF_TX_QUEUE_SIZE)
		return CAN_TX_PUSH_FULL;

	const unsigned slot = (buf->first + buf->pending) % CONFIG_CANIF_TX_QUEUE_SIZE;
	buf->frames[slot] = *msg;
	buf->latest[slot] = false;
	++buf->pending;
	return CAN_TX_PUSH_APPENDED;
}

can_tx_push_result_t can_tx_push_latest(can_tx_buf_t *buf, const can_msg_t *msg)
{
	if (buf == NULL || msg == NULL)
		return CAN_TX_PUSH_INVALID;

	for (unsigned i = buf->pending; i > 0; --i) {
		const unsigned slot = (buf->first + i - 1U) % CONFIG_CANIF_TX_QUEUE_SIZE;
		if (!same_key(&buf->frames[slot], msg))
			continue;
		/* A same-key explicit request is an ordering barrier. */
		if (!buf->latest[slot])
			break;
		buf->frames[slot] = *msg;
		return CAN_TX_PUSH_REPLACED;
	}

	if (buf->pending == CONFIG_CANIF_TX_QUEUE_SIZE)
		return CAN_TX_PUSH_FULL;

	const unsigned slot = (buf->first + buf->pending) % CONFIG_CANIF_TX_QUEUE_SIZE;
	buf->frames[slot] = *msg;
	buf->latest[slot] = true;
	++buf->pending;
	return CAN_TX_PUSH_APPENDED;
}

const can_msg_t *can_tx_peek(const can_tx_buf_t *buf)
{
	if (buf == NULL || buf->pending == 0)
		return NULL;
	return &buf->frames[buf->first];
}

bool can_tx_pop(can_tx_buf_t *buf)
{
	if (buf == NULL || buf->pending == 0)
		return false;
	buf->first = next_slot(buf->first);
	--buf->pending;
	return true;
}

unsigned can_tx_clear(can_tx_buf_t *buf)
{
	if (buf == NULL)
		return 0;
	const unsigned dropped = buf->pending;
	buf->first = 0;
	buf->pending = 0;
	return dropped;
}

unsigned can_tx_count(const can_tx_buf_t *buf)
{
	if (buf == NULL)
		return 0;
	return buf->pending;
}
