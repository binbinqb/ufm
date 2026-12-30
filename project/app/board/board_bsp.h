/**
 * @file board_bsp.h
 * @brief APP board resource initialization.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_APP_BOARD_BSP_H
#define UFM_APP_BOARD_BSP_H
#include "isotp.h"

/** @brief Restore Cache/prefetch and bring up the existing board diagnostics.
 * @param[out] params CAN ISO-TP endpoint, usable on successful initialization.
 * @return True when all original board checks and initialization succeed.
 */
bool board_bsp_init(IsoTp_Params *params);
/** @brief Read Flash load/error readiness without starting or clearing a command. */
bool board_media_ready(void);
#endif
