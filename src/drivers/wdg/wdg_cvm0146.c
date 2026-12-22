/**
 * @file    wdg_cvm0146.c
 * @brief   Configure and service the CVM0146 internal watchdog.
 * @details Owns the required SDK profile and the foreground refresh deadline.
 *          A product requiring the watchdog cannot leave startup without a
 *          matching configuration. External supervisors retain their board hooks.
 * @par File type
 * Platform implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-22
 */
#include "ulp/sys.h"
#include "ulp/wdg.h"
#if CONFIG_LIB_SHELL == 1 && CONFIG_WDG_CMD == 1
#include "shell/cmd.h"
#include <string.h>
#endif

__weak void cvm_external_wdg_init(void) {}
__weak void cvm_external_wdg_service(void) {}

#if CONFIG_IWDG_INTERVAL != 0 && (CONFIG_IWDG_INTERVAL < 10 || CONFIG_IWDG_INTERVAL > 131070)
#error CVM0146 watchdog interval must be 0 or 10..131070 ms
#endif
#if CONFIG_IWDG_INTERVAL > 0
/**
 * @brief Internal timeout in watchdog counts, rounded up to the next count.
 * @details 128 kHz LPO / 256 = 500 counts/s; one nominal count is 2 ms.
 */
#define WDG_TIMEOUT_COUNTS      ((CONFIG_IWDG_INTERVAL + 1U) / 2U)
#define WDG_REFRESH_PERIOD_MS   (CONFIG_IWDG_INTERVAL / 4U) /**< @brief Minimum time between periodic internal refresh writes, in ms. */
#define WDG_STATUS_READ_LIMIT   (4000000UL) /**< @brief Maximum status samples per wait, not milliseconds. */

/** @brief Inspect on this boot even without a console. Not a retained fault log. */
static volatile WdgDrv_StartResultType wdg_start_state;
static time_t refresh_deadline_ms; /**< @brief Opaque time_get deadline; never a raw tick. */
static unsigned periodic_refresh_writes; /**< @brief Excludes the Shell's one final test write. */
static bool periodic_refresh_inhibited;

/** @return True only after configuration or read-only acceptance of a running watchdog. */
static bool internal_wdg_ready(void)
{
    const WdgDrv_StartResultType state = wdg_start_state;
    return state == WDGDRV_CONFIGURED || state == WDGDRV_INHERITED;
}

/** @brief Apply the product's fixed run profile through the SDK.
 *  @return Whether the SDK configured, inherited or rejected this internal watchdog.
 */
static WdgDrv_StartResultType start_required_internal_wdg(void)
{
    WdgDrv_ConfigureType config;
    WdgDrv_GetDefaultConfig(&config);
    /* Product contract, not SDK defaults: a normal counter on the 128 kHz LPO. */
    config.clkSource = WDGDRV_CLK_SRC_LPO128K;
    config.prescalerEnable = 1U;
    config.timeoutValue = WDG_TIMEOUT_COUNTS;

    config.enable = 1U;
    config.winEnable = 0U;
    config.intEnable = 0U;
    config.debugModeEnable = 0U;
    config.stopModeEnable = 0U;
    config.updateEnable = 1U;
    config.flag = 1U; /* W1C a pending interrupt only when writing a new profile. */
    config.testMode = WDGDRV_TEST_MODE_DISABLED;
    config.tstRstEn = 0U;
    config.tstRstFlg = 0U;

    return WdgDrv_ConfigureChecked(&cvm_mcu.wdgDrv, &config, WDG_STATUS_READ_LIMIT);
}

/** @brief Write one refresh if the internal deadline is due; never services the board hook. */
static void service_internal_wdg(void)
{
    if (!internal_wdg_ready()) {
        return;
    }
    if (periodic_refresh_inhibited) {
        return;
    }
    if (time_left(refresh_deadline_ms) > 0) {
        return;
    }
    WdgDrv_Refresh(&cvm_mcu.wdgDrv);
    ++periodic_refresh_writes;
    refresh_deadline_ms = time_get(WDG_REFRESH_PERIOD_MS);
}
#endif

bool wdg_init(void)
{
#if CONFIG_IWDG_INTERVAL > 0
    wdg_start_state = start_required_internal_wdg();
    if (!internal_wdg_ready()) {
        return false;
    }
    refresh_deadline_ms = time_get(WDG_REFRESH_PERIOD_MS);
#endif
    cvm_external_wdg_init();
    return true;
}

void wdg_service(void)
{
#if CONFIG_IWDG_INTERVAL > 0
    service_internal_wdg();
#endif
    /* An internal watchdog not yet due, or inhibited for a test, does not own
     * the external supervisor's service window. */
    cvm_external_wdg_service();
}

#if CONFIG_LIB_SHELL == 1 && CONFIG_WDG_CMD == 1
#if CONFIG_IWDG_INTERVAL > 0
/** @return True after the final test write; later normal writes are inhibited. */
static bool stop_periodic_refresh(void)
{
    if (!internal_wdg_ready()) {
        return false;
    }
    if (periodic_refresh_inhibited) {
        return false;
    }
    WdgDrv_Refresh(&cvm_mcu.wdgDrv);
    /* One final reload starts the nominal test period; actual reset is a board observation. */
    periodic_refresh_inhibited = true;
    printf("Internal refresh stopped, nominal timeout=%u ms\n", WDG_TIMEOUT_COUNTS * 2U);
    return true;
}
#endif

/** @brief Report status or request the one-shot stop-refresh test.
 * @param[in] argc Number of Shell arguments including the command name.
 * @param[in] argv Shell argument strings.
 * @return Zero on status/accepted test, -1 for invalid or unavailable requests.
 */
static int wdg_cmd(int argc, char **argv)
{
    if (argc != 1) {
#if CONFIG_IWDG_INTERVAL > 0
        if (argc == 2 && strcmp(argv[1], "test") == 0) {
            if (stop_periodic_refresh()) {
                return 0;
            }
        }
#else
        (void)argv;
#endif
        printf("WDG [test] - stop internal refresh when configured\n");
        return -1;
    }

    printf("WDG reset_source=%u", ResetDrv_IsResetCaused(&cvm_mcu.resetDrv, RESETDRV_SOURCE_WDG));
#if CONFIG_IWDG_INTERVAL > 0
    printf(" enabled=%u timeout_ms=%u feeds=%u count=%u inhibited=%u",
        internal_wdg_ready(), WDG_TIMEOUT_COUNTS * 2U, periodic_refresh_writes,
        WdgDrv_GetCnt(&cvm_mcu.wdgDrv), periodic_refresh_inhibited);
#else
    printf(" internal=not-managed");
#endif
    printf("\n");
    return 0;
}
DECLARE_CMD(entry_wdg) = {"WDG", wdg_cmd, "internal watchdog status; test stops internal refresh"};
#endif
