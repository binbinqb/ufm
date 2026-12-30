/**
 * @file    board_bsp.h
 * @brief   Board interface for the standalone foreground.
 * @par File type
 * Board interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-29
 */
#ifndef UFM_BOARD_H
#define UFM_BOARD_H

#include "ulp/config.h"

#if CONFIG_MOD_GPIO == 1
/**
 * @brief Bind GPIO driver handles and configure declared GPIO pins.
 * @return Zero on success, or a negative GPIO initialization error.
 * @note Call once after SystemInit; declare all board GPIOs first.
 */
int board_gpio_init(void);
#endif

#if CONFIG_MOD_TIME == 1
/**
 * @brief Establish the 1 ms timebase with the existing UFM time service.
 * @note Call once after SystemInit and C runtime, with core interrupts unmasked,
 *       before time-dependent modules. Does not return on startup failure.
 */
void board_time_init(void);
#endif

#if CONFIG_DRIVER_CAN0 == 1 || CONFIG_DRIVER_CAN1 == 1 || \
    CONFIG_DRIVER_CAN2 == 1 || CONFIG_DRIVER_CAN3 == 1
#define BOARD_CAN_ENABLED 1
/**
 * @brief Bind selected CAN controller SDK handles without starting the controllers.
 * @note Call once after SystemInit, before per-channel init and status checks.
 *       Pin mux, transceivers, controller config and routes belong to the product.
 */
void board_can_bind(void);
#endif

/** @brief Wait for an interrupt. No periodic wakeup is guaranteed. */
void board_idle(void);

#endif
