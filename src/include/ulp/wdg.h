/**
 * @file    wdg.h
 * @brief   Startup and foreground watchdog service for CVM0146 products.
 * @details The current implementation supports CVM0146. A zero internal interval
 *          leaves that watchdog unmanaged; board-owned supervisors are independent.
 * @par File type
 * Platform driver interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-22
 */
#ifndef ULP_WDG_H
#define ULP_WDG_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Initialize watchdogs once from system startup, after platform clocks, time and board prerequisites.
 *  @retval true  Internal profile confirmed or not required; board init hook has run.
 *  @retval false Required internal profile unconfirmed; board init is not called. The hardware may already be counting.
 */
bool wdg_init(void);

/** @brief Service each completed foreground loop only after wdg_init returns true; never from an ISR. */
void wdg_service(void);

/** @brief Optional CVM board initialization, called once after internal acceptance or opt-out. */
void cvm_external_wdg_init(void);

/** @brief Optional board service on each completed loop; the board owns its timing window. */
void cvm_external_wdg_service(void);

#ifdef __cplusplus
}
#endif
#endif
