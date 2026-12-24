/** @file can_buf_tx_check.c
 *  @brief Exercise the foreground TX queue: append, replace, barrier, full and clear.
 *  @author binbina <qingbinjia@qq.com>
 */
#include <assert.h>
#include <stdint.h>
#include "can_buf_tx.h"

#ifdef NDEBUG
#error CanIf queue tests require active assertions
#endif

static can_msg_t frame(uint32_t id, uint8_t value)
{
	can_msg_t msg = {0};
	msg.id = id;
	msg.dlc = 8;
	msg.data[0] = value;
	return msg;
}

int main(void)
{
	can_tx_buf_t buf;
	can_msg_t sample = frame(0x100U, 1U);
	can_msg_t other = frame(0x200U, 9U);

	can_tx_init(&buf);
	assert(can_tx_count(&buf) == 0);
	assert(can_tx_peek(&buf) == NULL);
	assert(!can_tx_pop(&buf));
	assert(can_tx_clear(&buf) == 0);
	assert(can_tx_push(NULL, &sample) == CAN_TX_PUSH_INVALID);
	assert(can_tx_push(&buf, NULL) == CAN_TX_PUSH_INVALID);
	assert(can_tx_push_latest(&buf, NULL) == CAN_TX_PUSH_INVALID);

	/* Fill to the configured capacity with explicit requests. */
	for (unsigned i = 0; i < CONFIG_CANIF_TX_QUEUE_SIZE; ++i) {
		can_msg_t item = frame(0x100U + i, (uint8_t)i);
		assert(can_tx_push(&buf, &item) == CAN_TX_PUSH_APPENDED);
		assert(can_tx_count(&buf) == i + 1U);
	}
	assert(can_tx_push(&buf, &other) == CAN_TX_PUSH_FULL);
	assert(can_tx_push_latest(&buf, &other) == CAN_TX_PUSH_FULL);
	assert(can_tx_count(&buf) == CONFIG_CANIF_TX_QUEUE_SIZE);
	assert(can_tx_clear(&buf) == CONFIG_CANIF_TX_QUEUE_SIZE);
	assert(can_tx_count(&buf) == 0);

	/* Periodic update in place keeps the queue position. */
	can_msg_t a1 = frame(0x100U, 1U);
	can_msg_t a2 = frame(0x100U, 2U);
	assert(can_tx_push_latest(&buf, &a1) == CAN_TX_PUSH_APPENDED);
	assert(can_tx_push_latest(&buf, &a2) == CAN_TX_PUSH_REPLACED);
	assert(can_tx_count(&buf) == 1);
	const can_msg_t *head = can_tx_peek(&buf);
	assert(head != NULL && head->id == 0x100U && head->data[0] == 2U);
	assert(can_tx_pop(&buf));
	assert(can_tx_count(&buf) == 0);
	assert(can_tx_peek(&buf) == NULL);

	can_tx_init(&buf);
#if CONFIG_CANIF_TX_QUEUE_SIZE >= 2
	/* A different-key explicit frame does not block periodic replacement. */
	assert(can_tx_push_latest(&buf, &a1) == CAN_TX_PUSH_APPENDED);
	assert(can_tx_push(&buf, &other) == CAN_TX_PUSH_APPENDED);
	assert(can_tx_push_latest(&buf, &a2) == CAN_TX_PUSH_REPLACED);
	assert(can_tx_count(&buf) == 2);
	head = can_tx_peek(&buf);
	assert(head != NULL && head->id == 0x100U && head->data[0] == 2U);
	assert(can_tx_pop(&buf));
	head = can_tx_peek(&buf);
	assert(head != NULL && head->id == 0x200U && head->data[0] == 9U);
	assert(can_tx_pop(&buf));
	assert(can_tx_count(&buf) == 0);

	/* Same-key explicit request is a barrier; new value must append behind it. */
	can_tx_init(&buf);
	can_msg_t a3 = frame(0x100U, 3U);
	assert(can_tx_push_latest(&buf, &a1) == CAN_TX_PUSH_APPENDED);
	assert(can_tx_push(&buf, &a2) == CAN_TX_PUSH_APPENDED);
	can_tx_push_result_t appended = can_tx_push_latest(&buf, &a3);
	if (CONFIG_CANIF_TX_QUEUE_SIZE > 2)
		assert(appended == CAN_TX_PUSH_APPENDED);
	else
		assert(appended == CAN_TX_PUSH_FULL);
	assert(can_tx_peek(&buf) != NULL && can_tx_peek(&buf)->data[0] == 1U);
#endif

	/* Different IDE or RTR is a different key even with the same numeric ID. */
#if CONFIG_CANIF_TX_QUEUE_SIZE >= 3
	can_tx_init(&buf);
	can_msg_t ext = frame(0x100U, 7U);
	ext.ide = 1;
	can_msg_t rtr = frame(0x100U, 8U);
	rtr.rtr = 1;
	assert(can_tx_push_latest(&buf, &a1) == CAN_TX_PUSH_APPENDED);
	assert(can_tx_push_latest(&buf, &ext) == CAN_TX_PUSH_APPENDED);
	assert(can_tx_push_latest(&buf, &rtr) == CAN_TX_PUSH_APPENDED);
	assert(can_tx_count(&buf) == 3);
	assert(can_tx_clear(&buf) == 3);
	assert(can_tx_count(&buf) == 0);
#else
	(void)a1;
#endif
	return 0;
}
