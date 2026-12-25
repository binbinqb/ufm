/**
 * @file    rst.h
 * @brief   CVM0146 startup reset-source snapshot and diagnostic classification.
 * @details Captures only the fourteen SDK-supported sources. Sticky history
 *          and diagnostic priority are not cold-start admission evidence.
 * @par File type
 * Platform driver interface.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#ifndef ULP_RST_H
#define ULP_RST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Stable supported-source bit positions; COUNT and UNKNOWN are not sources. */
typedef enum {
    RST_CAUSE_WDG = 0,
    RST_CAUSE_SYS = 1,
    RST_CAUSE_LOCKUP = 2,
    RST_CAUSE_PIN = 3,
    RST_CAUSE_MDMAP = 4,
    RST_CAUSE_PLL_LOSS = 5,
    RST_CAUSE_CMUF = 6,
    RST_CAUSE_CMUP = 7,
    RST_CAUSE_CMUS = 8,
    RST_CAUSE_FCCU = 9,
    RST_CAUSE_STDBY_EXIT = 10,
    RST_CAUSE_FLS_INITIAL = 11,
    RST_CAUSE_LVR = 12,
    RST_CAUSE_POR = 13,
    RST_CAUSE_COUNT = 14,
    RST_CAUSE_UNKNOWN = 15
} rst_cause_t;

/** @brief The two startup masks, not atomic raw-register images. */
typedef struct {
    uint16_t recent_mask; /**< Captured SDK-supported recent reset sources. */
    uint16_t sticky_mask; /**< Captured SDK-supported sticky reset sources. */
} rst_snapshot_t;

/** @brief Capture both supported-source masks from sys_init, after Mcu_Init returns.
 * @note Repeated calls do not read the SDK again. */
void rst_capture_startup(void);

/**
 * @brief Copy the startup snapshot from foreground context without additional hardware reads.
 * @param[out] out Destination; unchanged on failure.
 * @retval true Startup snapshot available, including all-zero masks.
 * @retval false Uncaptured or null output.
 */
bool rst_get_snapshot(rst_snapshot_t *out);

/**
 * @brief Classify a recent mask for diagnostic display only.
 * @param[in] recent_mask Supported recent-source bits, not sticky history.
 * @return Highest-priority diagnostic cause; UNKNOWN for zero or unsupported bits.
 */
rst_cause_t rst_primary(uint16_t recent_mask);

#ifdef __cplusplus
}
#endif
#endif
