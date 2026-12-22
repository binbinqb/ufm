#ifndef TURN_COMM_H
#define TURN_COMM_H

#include <stdbool.h>
#include <stdint.h>

bool comm_init(void);
void comm_rx_run(uint32_t elapsed);
void comm_tx_run(uint32_t elapsed);

#endif
