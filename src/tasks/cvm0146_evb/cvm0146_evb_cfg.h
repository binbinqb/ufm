#ifndef CVM0146_EVB_CFG_H
#define CVM0146_EVB_CFG_H

#include <stdint.h>
#include "board_cfg.h"

/** @brief Return the latest reset cause in EVB wire format, or Invalid. */
uint32_t evb_reset_reason(void);

int evb_adc_init(void);
int evb_i2c_init(void);
void evb_peripherals_init(void);

#if CONFIG_DRIVER_SPI1 == 1 && CONFIG_LIB_SHELL == 1 && CONFIG_EVB_LIS_CMD == 1
int evb_lis_read_xyz(uint8_t *id, int xyz[3]);
#endif

#endif
