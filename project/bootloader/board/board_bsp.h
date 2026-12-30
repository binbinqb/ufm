/**
 * @file board_bsp.h
 * @brief Boot early board preparation and physical startup facts.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_BOARD_BSP_H
#define UFM_BOOT_BOARD_BSP_H
#include <stdbool.h>

/** @brief Prepare hardware in the original startup order.
 * @param[out] app_request Consumed APP handoff request.
 * @param[out] maintenance_strap Latched S2 state.
 * @return True if media and Cache/prefetch readiness checks pass.
 */
bool board_bsp_prepare(bool *app_request, bool *maintenance_strap);
/** @brief Read Flash load/error readiness without starting or clearing a command. */
bool board_media_ready(void);
#endif
