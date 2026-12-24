/**
 * @file can_buf_rx_thread.c
 * @brief Host regression of SPSC publication with concurrent producer and consumer.
 * @author binbina <qingbinjia@qq.com>
 */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include "can_buf_rx.h"

#ifdef NDEBUG
#error CanIf queue tests require active assertions
#endif

#define FRAME_COUNT (160000U)

static can_rx_buf_t queue;

static can_msg_t make_frame(unsigned sequence)
{
	can_msg_t frame = {
		.id = sequence,
		.dlc = 8,
		.ide = 1,
	};
	for (unsigned i = 0; i < sizeof(frame.data); ++i)
		frame.data[i] = (uint8_t)(sequence * 17U + (sequence >> 8U) + i * 31U);
	return frame;
}

static uint32_t capture_tick(unsigned sequence)
{
	return UINT32_MAX - 1000U + sequence;
}

static void *produce(void *unused)
{
	(void)unused;
	for (unsigned sequence = 0; sequence < FRAME_COUNT; ++sequence) {
		can_msg_t frame = make_frame(sequence);
		unsigned depth;
		do {
			depth = can_rx_push(&queue, &frame, capture_tick(sequence));
			if (depth == 0U)
				sched_yield();
		} while (depth == 0U);
		assert(depth <= CONFIG_CANIF_RX_QUEUE_SIZE);
	}
	return NULL;
}

int main(void)
{
	pthread_t producer;
	can_rx_init(&queue);
	assert(pthread_create(&producer, NULL, produce, NULL) == 0);
	for (unsigned sequence = 0; sequence < FRAME_COUNT; ++sequence) {
		can_msg_t frame;
		can_msg_t expected = make_frame(sequence);
		unsigned slot;
		uint32_t received_ms;

		while (!can_rx_pop(&queue, &frame, &received_ms, &slot))
			sched_yield();
		assert(slot == sequence % CAN_RX_SLOTS);
		assert(frame.id == expected.id && frame.ide == expected.ide);
		assert(frame.dlc == expected.dlc && frame.rtr == expected.rtr);
		assert(received_ms == capture_tick(sequence));
		for (unsigned i = 0; i < sizeof(frame.data); ++i)
			assert(frame.data[i] == expected.data[i]);
		assert(can_rx_position(&queue) < CAN_RX_SLOTS);
	}
	assert(pthread_join(producer, NULL) == 0);
	can_msg_t frame;
	unsigned slot;
	uint32_t received_ms;
	assert(!can_rx_pop(&queue, &frame, &received_ms, &slot));
	assert(can_rx_position(&queue) == FRAME_COUNT % CAN_RX_SLOTS);
	return 0;
}
