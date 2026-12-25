/**
 * @file    rst_cvm0146.c
 * @brief   Capture CVM0146 reset facts once through the public SDK read API.
 * @details Start after Mcu_Init binds the reset handle. RAM-only snapshot,
 *          independent of clock ticks, console, watchdog and product policy.
 * @par File type
 * Platform driver implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
/*
 * sys_init -> rst_capture_startup -> SDK recent/sticky reads -> snapshot.
 * A2 probe_start -> rst_get_snapshot -> copy only; rst_primary -> pure display.
 * Snapshot publication is single-writer startup/foreground only; no ISR callers.
 */
#include "ulp/sys.h"
#include "ulp/rst.h"

#define RST_SUPPORTED_MASK (0x3FFFU) /**< @brief Fourteen SDK-supported source bits. */

/* Stable UFM bit positions explicitly select the named vendor source. */
static const ResetDrv_SourceType reset_sources[] = {
    [RST_CAUSE_WDG] = RESETDRV_SOURCE_WDG,
    [RST_CAUSE_SYS] = RESETDRV_SOURCE_SYS,
    [RST_CAUSE_LOCKUP] = RESETDRV_SOURCE_LOCKUP,
    [RST_CAUSE_PIN] = RESETDRV_SOURCE_PIN,
    [RST_CAUSE_MDMAP] = RESETDRV_SOURCE_MDMAP,
    [RST_CAUSE_PLL_LOSS] = RESETDRV_SOURCE_PLL_LOSS,
    [RST_CAUSE_CMUF] = RESETDRV_SOURCE_CMUF,
    [RST_CAUSE_CMUP] = RESETDRV_SOURCE_CMUP,
    [RST_CAUSE_CMUS] = RESETDRV_SOURCE_CMUS,
    [RST_CAUSE_FCCU] = RESETDRV_SOURCE_FCCU,
    [RST_CAUSE_STDBY_EXIT] = RESETDRV_SOURCE_STDBY_EXIT,
    [RST_CAUSE_FLS_INITIAL] = RESETDRV_SOURCE_FLS_INITIAL,
    [RST_CAUSE_LVR] = RESETDRV_SOURCE_LVR,
    [RST_CAUSE_POR] = RESETDRV_SOURCE_POR
};

/* C99 compile-time gates: additions to either source count need review. */
typedef char rst_sdk_count_check[1 / ((unsigned)RESETDRV_SOURCE_NUM == (unsigned)RST_CAUSE_COUNT)];
typedef char rst_map_count_check[1 / (sizeof(reset_sources) / sizeof(reset_sources[0]) == (unsigned)RST_CAUSE_COUNT)];

/* Diagnostic preference only, never a boot qualification or hardware severity. */
static const rst_cause_t primary_order[] = {
    RST_CAUSE_PLL_LOSS, RST_CAUSE_CMUP, RST_CAUSE_CMUF, RST_CAUSE_CMUS,
    RST_CAUSE_FCCU, RST_CAUSE_WDG, RST_CAUSE_LOCKUP, RST_CAUSE_SYS,
    RST_CAUSE_PIN, RST_CAUSE_MDMAP, RST_CAUSE_LVR, RST_CAUSE_POR,
    RST_CAUSE_STDBY_EXIT, RST_CAUSE_FLS_INITIAL
};

static rst_snapshot_t startup_snapshot;
static bool captured;

void rst_capture_startup(void)
{
    if (captured)
        return;

    rst_snapshot_t snapshot = {0};
    for (unsigned i = 0; i < (unsigned)RST_CAUSE_COUNT; ++i) {
        uint16_t bit = (uint16_t)(1U << i);
        ResetDrv_SourceType source = reset_sources[i];

        if (ResetDrv_IsResetCaused(&cvm_mcu.resetDrv, source))
            snapshot.recent_mask |= bit;
        if (ResetDrv_IsResetSticky(&cvm_mcu.resetDrv, source))
            snapshot.sticky_mask |= bit;
    }

    /* Publish both masks together to later foreground consumers. */
    startup_snapshot = snapshot;
    captured = true;
}

bool rst_get_snapshot(rst_snapshot_t *out)
{
    if (out == NULL)
        return false;
    if (!captured)
        return false;

    *out = startup_snapshot;
    return true;
}

rst_cause_t rst_primary(uint16_t recent_mask)
{
    if ((recent_mask & (uint16_t)~RST_SUPPORTED_MASK) != 0U)
        return RST_CAUSE_UNKNOWN;

    for (unsigned i = 0; i < sizeof(primary_order) / sizeof(primary_order[0]); ++i) {
        rst_cause_t cause = primary_order[i];
        if ((recent_mask & (uint16_t)(1U << (unsigned)cause)) != 0U)
            return cause;
    }
    return RST_CAUSE_UNKNOWN;
}
