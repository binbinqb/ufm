#ifndef EVB_CANIF_CFG_H
#define EVB_CANIF_CFG_H

/* CAN0 diagnostic identifiers. DBC IDs come from dbc_generated_can0.h. */
#define EVB_DIAG_PHYS 0x7e0u
#define EVB_DIAG_FUNC 0x7dfu
#define EVB_DIAG_RESP 0x7e8u

int evb_canif_init(void);
#include <stdint.h>
uint32_t evb_canif_rx_run(void);
void evb_canif_tx_run(uint32_t elapsed);
#endif
