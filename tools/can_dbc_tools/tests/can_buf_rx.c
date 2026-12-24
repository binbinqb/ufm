/** @file can_buf_rx.c
 *  @brief Exercise the private SPSC interface with real frame storage at three capacities.
 *  @author binbina <qingbinjia@qq.com>
 */
#include <assert.h>
#include "can_buf_rx.h"

#ifdef NDEBUG
#error CanIf queue tests require active assertions
#endif

int main(void)
{
	can_rx_buf_t buf;
	can_msg_t sample = { .id = 0x123U, .ide = 1, .dlc = 8 };
	can_msg_t out = { .id = 0x55U };
	unsigned expected_slot = 0;
	unsigned slot = UINT32_MAX;
	uint32_t received_ms = 123;

	can_rx_init(&buf);
	assert(can_rx_position(&buf) == 0);
	assert(!can_rx_pop(&buf, &out, &received_ms, &slot));
	assert(out.id == 0x55U && received_ms == 123U && slot == UINT32_MAX);
	assert(can_rx_push(&buf, NULL, 0) == 0);
	for (unsigned cycle = 0; cycle < CAN_RX_SLOTS + 1U; ++cycle) {
		for (unsigned i = 0; i < CONFIG_CANIF_RX_QUEUE_SIZE; ++i) {
			sample.data[7] = (uint8_t)i;
			assert(can_rx_push(&buf, &sample, UINT32_MAX + i) == i + 1U);
		}
		assert(can_rx_push(&buf, &sample, 0) == 0);
		assert(!can_rx_pop(&buf, &out, NULL, &slot));
		assert(!can_rx_pop(&buf, NULL, &received_ms, &slot));
		assert(!can_rx_pop(&buf, &out, &received_ms, NULL));
		for (unsigned i = 0; i < CONFIG_CANIF_RX_QUEUE_SIZE; ++i) {
			assert(can_rx_pop(&buf, &out, &received_ms, &slot));
			assert(slot == expected_slot && received_ms == UINT32_MAX + i);
			assert(out.id == sample.id && out.ide == 1 && out.dlc == 8);
			assert(out.data[7] == (uint8_t)i);
			expected_slot = (expected_slot + 1U) % CAN_RX_SLOTS;
		}
		assert(!can_rx_pop(&buf, &out, &received_ms, &slot));
		assert(can_rx_position(&buf) == expected_slot);
	}
	assert(can_rx_push(&buf, &sample, 0) == 1);
	can_rx_init(&buf);
	assert(can_rx_position(&buf) == 0);
	assert(!can_rx_pop(&buf, &out, &received_ms, &slot));
	return 0;
}
