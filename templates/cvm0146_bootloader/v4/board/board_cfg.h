/**
 * @file board_cfg.h
 * @brief Product-private CVM0146 EVB CAN0 startup.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOARD_CFG_H
#define UFM_BOARD_CFG_H

#include <stdbool.h>

/** @brief Start CAN0; return false on any pin, transceiver or controller error. */
bool board_can0_init(void);

#endif
