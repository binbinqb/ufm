/**
 * @file    can_buf_rx.c
 * @brief   Transfer complete Classic CAN frames from one RX ISR to the foreground.
 * @details One spare slot distinguishes empty from full. A full queue keeps the older frames.
 * @par File type
 * CanIf internal implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */

/*
 * canif_init      -> can_rx_init       (before installing ISR callbacks)
 * ISR receive     -> can_rx_push       frame + arrival_ms -> release head
 * foreground      -> can_rx_pop        acquire head -> copy pair -> release tail
 * route re-enable -> can_rx_position   snapshot head; CanIf interprets the fence
 *
 * Example: [0] [1: old] [2: old] [3: next write]
 *                tail                 head / first_new
 * Return the slot just read, not the advanced tail. Only CanIf selects routes.
 */
#include "can_buf_rx.h"

/** @brief Advance a physical slot, wrapping after the last index. No slot is permanently reserved. */
static unsigned next_slot(unsigned slot)
{
	if (slot == CONFIG_CANIF_RX_QUEUE_SIZE)
		return 0;
	return slot + 1U;
}

void can_rx_init(can_rx_buf_t *buf)
{
	if (buf == NULL)
		return;
	atomic_init(&buf->head, 0U);
	atomic_init(&buf->tail, 0U);
}

unsigned can_rx_push(can_rx_buf_t *buf, const can_msg_t *msg, uint32_t received_ms)
{
	if (buf == NULL || msg == NULL)
		return 0;

	unsigned head = atomic_load_explicit(&buf->head, memory_order_relaxed);
	unsigned next = next_slot(head);
	unsigned tail = atomic_load_explicit(&buf->tail, memory_order_acquire);
	if (next == tail)
		return 0;

	buf->frames[head] = *msg;
	buf->arrival_ms[head] = received_ms;
	atomic_store_explicit(&buf->head, next, memory_order_release);

	/* Use the same tail snapshot even if the foreground has since consumed a frame. */
	if (next > tail)
		return next - tail;
	return CAN_RX_SLOTS - (tail - next);
}

bool can_rx_pop(can_rx_buf_t *buf, can_msg_t *msg, uint32_t *received_ms, unsigned *slot)
{
	if (buf == NULL || msg == NULL)
		return false;
	if (received_ms == NULL || slot == NULL)
		return false;

	unsigned tail = atomic_load_explicit(&buf->tail, memory_order_relaxed);
	if (tail == atomic_load_explicit(&buf->head, memory_order_acquire))
		return false;

	*msg = buf->frames[tail];
	*received_ms = buf->arrival_ms[tail];
	*slot = tail;
	atomic_store_explicit(&buf->tail, next_slot(tail), memory_order_release);
	return true;
}

unsigned can_rx_position(const can_rx_buf_t *buf)
{
	return atomic_load_explicit(&buf->head, memory_order_acquire);
}

#if CONFIG_CAN_MANAGED == 1
bool can_rx_pending(const can_rx_buf_t *buf)
{
	const unsigned tail = atomic_load_explicit(&buf->tail, memory_order_relaxed);
	return tail != atomic_load_explicit(&buf->head, memory_order_acquire);
}
#endif
