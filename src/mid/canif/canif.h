#ifndef ULP_CANIF_H
#define ULP_CANIF_H
#include "ulp/can.h"
#include <stdbool.h>

#if CONFIG_CANIF_RX_QUEUE_SIZE < 1 || CONFIG_CANIF_TX_QUEUE_SIZE < 1
#error CanIf requires positive queue lengths
#endif

typedef struct {
    unsigned first_new;
    bool armed;
} canif_rx_fence_t;

typedef struct {
	unsigned channel;
	uint32_t cid, mask; /* CAN_MSK_IDE, CAN_MSK_RTR and identifier bits */
	void (*receive)(unsigned channel, const can_msg_t *msg);
	void (*receive_timed)(unsigned channel, const can_msg_t *msg, uint32_t received_ms);
    canif_rx_fence_t *rx_fence; /* Optional; one per independently gated route. */
} canif_route_t;

typedef struct {
	const can_bus_t *bus;
	can_msg_t rx[CONFIG_CANIF_RX_QUEUE_SIZE + 1];
	uint32_t rx_ms[CONFIG_CANIF_RX_QUEUE_SIZE + 1];
	can_msg_t tx[CONFIG_CANIF_TX_QUEUE_SIZE];
	bool tx_latest[CONFIG_CANIF_TX_QUEUE_SIZE];
	unsigned head, tail, first, pending;
	unsigned index, submitted, tx_drop, bus_off;
	volatile unsigned received, rx_drop;
	can_rx_handler_t observer;
} canif_channel_t;

/* Storage belongs to the application. Only RX enqueue runs in IRQ context. */
int canif_init(canif_channel_t *channels, unsigned count,
		const canif_route_t *routes, unsigned route_count);
canif_channel_t *canif_find(const can_bus_t *bus);
typedef enum {
    CANIF_TX_ACCEPTED = 0,
    CANIF_TX_BUSY = -1,
    CANIF_TX_OFFLINE = -2,
    CANIF_TX_INVALID = -3
} canif_tx_result_t;

/* ACCEPTED means the frame was copied into the CanIf queue. */
canif_tx_result_t canif_send(unsigned channel, const can_msg_t *msg);
/* Replace an unsent periodic frame of the same ID/IDE. Never merges FIFO traffic. */
canif_tx_result_t canif_send_latest(unsigned channel, const can_msg_t *msg);
/* Foreground only. Skip frames already published to the RX FIFO for this route.
 * This never removes frames from the channel or suppresses other routes. */
bool canif_rx_fence_arm(unsigned channel, canif_rx_fence_t *fence);
void canif_rx_run(void);
void canif_tx_run(void);
void canif_run(void);
#endif
