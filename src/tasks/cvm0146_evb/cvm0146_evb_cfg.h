#ifndef CVM0146_EVB_CFG_H
#define CVM0146_EVB_CFG_H

#include "board_cfg.h"

int evb_adc_init(void);
int evb_i2c_init(void);
void evb_peripherals_init(void);

#if CONFIG_DRIVER_SPI1 == 1 && CONFIG_LIB_SHELL == 1 && CONFIG_EVB_LIS_CMD == 1
#include <stdint.h>
int evb_lis_read_xyz(uint8_t *id, int xyz[3]);
#endif

#endif
