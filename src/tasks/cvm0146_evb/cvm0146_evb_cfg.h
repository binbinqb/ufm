#ifndef CVM0146_EVB_CFG_H
#define CVM0146_EVB_CFG_H

enum {
	EVB_S2 = 1 << 0,
	EVB_S3 = 1 << 1,
	EVB_S4 = 1 << 2,
};

#include <stdbool.h>
#include <stdint.h>
#include "evb_load_requests.h"
void rte_io_run(uint32_t now_ms, bool s2_pressed, evb_load_outputs_t outputs);
int evb_adc_init(void);
int evb_can_init(void);
int evb_i2c_init(void);
void evb_peripherals_init(void);
unsigned evb_buttons(void);

#endif
