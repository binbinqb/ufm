/**
 * @file    wdg_startup.c
 * @brief   Check whether CVM0146 sys_init may release the application.
 * @details Executes the real watchdog code and models only register status,
 *          IRQ masking and the other startup calls. No board or clock model.
 * @par File type
 * Host test.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-22
 */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "ulp/sys.h"
#include "wdg_reg.h"
#include WDG_IMPLEMENTATION

/** @brief Expected application mode bits, specified independently of the driver constant. */
#define RUN_CS (WDG_CS_EN_MASK | WDG_CS_PRES_MASK | WDG_CS_UPDATE_MASK | \
                (1UL << WDG_CS_CLK_SHIFT))
#define ACK_CS (WDG_CS_RCS_MASK | WDG_CS_CSD_MASK) /**< @brief Simulated hardware status after acceptance. */
#define REFRESH_KEY (0xB480A602UL) /**< @brief Expected 32-bit refresh command written to CNT. */

static WdgRegType bank;
static jmp_buf stopped;
static const char *scenario;
static unsigned primask, initial_mask, config_transactions, reads, legacy_ack_reads, ready;
static unsigned sync_delay, first_delay;
static uint32_t now_ms;
unsigned ext_init, ext_feed;

static bool named(const char *name) { return strcmp(scenario, name) == 0; }
void Mcu_Init(McuType *mcu)
{
    static FtfcRegType flash_bank = {.FSTAT = FTFC_FSTAT_FL_DONE_MASK};
    mcu->flashDrv.reg = &flash_bank;
    WdgDrv_Init(&mcu->wdgDrv, &bank);
}
void __sys_init(void) {}
void time_init(void) {}
void led_init(void) {}
void console_Init(void) {}
void shell_Init(void) {}
void __sys_ready(void) { ++ready; }
void time_isr(void) {}
void __sys_tick(void) {}
uint32_t __get_PRIMASK(void) { return primask; }
void __disable_irq(void) { primask = 1U; }
time_t time_get(int ms)
{
    uint32_t deadline = now_ms + (uint32_t)ms;
    if (deadline == 0U) {
        return 1;
    }
    return deadline;
}

int32_t time_left(time_t deadline) { return (int32_t)((uint32_t)deadline - now_ms); }
void host_stop(void) { longjmp(stopped, 1); }
int ResetDrv_IsResetCaused(int *drv, int cause) { (void)drv; (void)cause; return 0; }

uint32_t host_cs(const WdgRegType *reg)
{
    assert(reg == &bank && primask == initial_mask);
    ++reads;
    if (first_delay != 0U && --first_delay == 0U)
        bank.CS |= WDG_CS_RCS_MASK;
    if (sync_delay != 0U && --sync_delay == 0U)
        bank.CS |= WDG_CS_CSD_MASK;
    return bank.CS;
}

/* Only used by the legacy API: script the documented synchronizer edges.
 * The host checks its old write values and ordering, not physical time. */
uint8_t legacy_success(WdgRegType *reg)
{
    assert(reg == &bank && named("legacy-enabled") == false);
    assert(bank.CNT == 0xD928C520UL && bank.TOVAL == 23U);
    if (named("legacy-window")) assert(bank.CS == (RUN_CS | WDG_CS_FLG_MASK | WDG_CS_WIN_MASK));
    else assert(bank.CS == (RUN_CS | WDG_CS_FLG_MASK));
    ++legacy_ack_reads;
    return 1U;
}

uint8_t legacy_done(WdgRegType *reg)
{
    assert(reg == &bank);
    ++reads;
    return 1U;
}

void __set_PRIMASK(uint32_t value)
{
    assert(primask == 1U && value == initial_mask && config_transactions == 0U);
    /* Only the three required values may have been issued at this boundary.
     * W1C/RO and delayed ACK are hardware semantics supplied by this fixture. */
    assert(bank.CNT == 0xD928C520UL);
    assert(bank.CS == (RUN_CS | WDG_CS_FLG_MASK));
    assert(bank.TOVAL == 2000U);
    ++config_transactions;
    primask = value;
    bank.CS = RUN_CS;
    if (named("post-first-stuck"))
        bank.CS |= WDG_CS_CSD_MASK;
    else if (named("post-sync-stuck") || named("post-sync-masked"))
        bank.CS |= WDG_CS_RCS_MASK;
    else if (named("delayed")) {
        first_delay = 3U;
        sync_delay = 9U;
    } else
        bank.CS |= ACK_CS;
    if (named("write-ignored")) bank.CS &= ~WDG_CS_EN_MASK;
    if (named("post-unlocked")) bank.CS |= WDG_CS_ULK_MASK;
    if (named("post-test")) bank.TEST = 2U;
}

#if CONFIG_IWDG_INTERVAL > 0
static WdgDrv_StartResultType prepare(void)
{
    static const struct { const char *name; uint32_t flip; } bad_cs[] = {
        {"inherit-int", WDG_CS_INTR_MASK}, {"inherit-debug", WDG_CS_DEBUG_MASK},
        {"inherit-stop", WDG_CS_STOP_MASK}, {"inherit-window", WDG_CS_WIN_MASK},
        {"inherit-lpo", 1UL << WDG_CS_CLK_SHIFT}, {"inherit-div", WDG_CS_PRES_MASK},
        {"inherit-update", WDG_CS_UPDATE_MASK}, {"inherit-rcs", WDG_CS_RCS_MASK}
    };
    /* Textual reset premise (EN=0); keep the documented CLK and TOVAL defaults. */
    bank.CS = (1UL << WDG_CS_CLK_SHIFT) | WDG_CS_UPDATE_MASK | WDG_CS_CSD_MASK;
    bank.TOVAL = 0xFFFFU;
    bank.CNT = 73U;
    if (named("rm-reset-image")) {
        /* RM V2.5 CS reset table conflicts with the text stating EN=0. */
        bank.CS = 0x000102A0UL;
        bank.TOVAL = 0xFFFFU;
        return WDGDRV_PROFILE_MISMATCH;
    }
    if (named("cold-masked") || named("post-sync-masked")) initial_mask = 1U;
    if (named("pre-sync-stuck")) { bank.CS &= ~WDG_CS_CSD_MASK; return WDGDRV_SYNC_BEFORE_TIMEOUT; }
    if (named("locked-disabled")) { bank.CS &= ~WDG_CS_UPDATE_MASK; return WDGDRV_NOT_WRITABLE; }
    if (named("prior-open")) { bank.CS |= WDG_CS_ULK_MASK; return WDGDRV_NOT_WRITABLE; }
    if (named("byte-test")) { bank.TEST = 3U; return WDGDRV_TEST_MODE_ACTIVE; }
    if (named("post-first-stuck")) return WDGDRV_FIRST_CONFIG_TIMEOUT;
    if (named("post-sync-stuck") || named("post-sync-masked")) return WDGDRV_SYNC_AFTER_TIMEOUT;
    if (named("write-ignored") || named("post-unlocked") || named("post-test")) return WDGDRV_PROFILE_MISMATCH;
    if (named("disabled-reconfigure")) bank.CS |= WDG_CS_RCS_MASK;
    if (strncmp(scenario, "inherit", 7U) != 0) return WDGDRV_CONFIGURED;

    bank.CS = RUN_CS | ACK_CS;
    bank.TOVAL = 2000U;
    bank.TEST = 1U; /* Normal user mode after hardware tests: acceptable. */
    if (named("inherit-timeout")) { bank.TOVAL = 123U; return WDGDRV_PROFILE_MISMATCH; }
    for (unsigned i = 0; i < sizeof(bad_cs) / sizeof(bad_cs[0]); ++i) {
        if (named(bad_cs[i].name)) {
            bank.CS ^= bad_cs[i].flip;
            return WDGDRV_PROFILE_MISMATCH;
        }
    }
    return WDGDRV_INHERITED;
}
#endif

int main(int argc, char **argv)
{
    assert(argc == 2);
    scenario = argv[1];
#if CONFIG_IWDG_INTERVAL > 0
    if (strncmp(scenario, "legacy-", 7U) == 0) {
        WdgDrvType obj;
        WdgDrv_ConfigureType config;
        WdgDrv_Init(&obj, &bank);
        WdgDrv_GetDefaultConfig(&config);
        config.enable = 1U;
        config.prescalerEnable = 1U;
        config.timeoutValue = 23U;
        config.winEnable = named("legacy-window");
        config.windowValue = 5U;
        bank.CS = WDG_CS_UPDATE_MASK;
        if (named("legacy-enabled")) bank.CS |= WDG_CS_EN_MASK;
        WdgDrv_Configure(&obj, &config);
        if (named("legacy-enabled"))
            assert(bank.CNT == 0U && bank.TOVAL == 0U && legacy_ack_reads == 0U && reads == 1U);
        else if (named("legacy-window"))
            assert(bank.WIN == 5U && legacy_ack_reads == 1U && reads == 3U);
        else
            assert(bank.WIN == 0U && legacy_ack_reads == 1U && reads == 2U);
        assert(config_transactions == 0U && primask == 0U);
        return 0;
    }
    if (strncmp(scenario, "sdk-", 4U) == 0) {
        WdgDrvType obj;
        WdgDrv_ConfigureType config;
        WdgDrv_Init(&obj, &bank);
        WdgDrv_GetDefaultConfig(&config);
        config.enable = 1U;
        config.tstRstFlg = 0U;
        uint32_t budget = 1U;
        WdgDrv_StartResultType expected = WDGDRV_UNSUPPORTED_MODE;
        if (named("sdk-window")) config.winEnable = 1U;
        else if (named("sdk-test")) config.testMode = WDGDRV_TEST_MODE_LOW;
        else if (named("sdk-test-clear")) config.tstRstFlg = 1U;
        else if (named("sdk-test-reset")) config.tstRstEn = 1U;
        else if (named("sdk-disable")) config.enable = 0U;
        else if (named("sdk-zero-budget")) { budget = 0U; expected = WDGDRV_INVALID_ARGUMENT; }
        else if (named("sdk-bad-timeout")) { config.timeoutValue = 65536U; expected = WDGDRV_INVALID_ARGUMENT; }
        else { assert(!"unknown SDK scenario"); }
        assert(WdgDrv_ConfigureChecked(&obj, &config, budget) == expected);
        assert(config_transactions == 0U && reads == 0U && bank.CNT == 0U && primask == 0U);
        return 0;
    }
    WdgDrv_StartResultType expected = prepare();
    if (named("wrap")) {
        /* The first 1000 ms deadline lands on reserved tick zero. */
        now_ms = UINT32_MAX - 999U;
    }
    const bool needs_write = named("post-first-stuck") || named("post-sync-stuck") ||
        named("post-sync-masked") || named("post-unlocked") || named("post-test") || named("write-ignored") ||
        expected == WDGDRV_CONFIGURED;
    primask = initial_mask;
    const int failed = setjmp(stopped);
    if (!failed)
        sys_init();
    assert(wdg_start_state == expected && primask == initial_mask);
    assert(config_transactions == (unsigned)needs_write);
    if (failed) {
        assert(expected != WDGDRV_CONFIGURED && expected != WDGDRV_INHERITED);
        assert(!ready && !ext_init && !ext_feed);
        return 0;
    }
    assert(expected == WDGDRV_CONFIGURED || expected == WDGDRV_INHERITED);
    if (expected == WDGDRV_INHERITED) assert(bank.CNT == 73U);
    assert(ready == 1U && ext_init == 1U && reads != 0U);
    if (named("delayed")) assert(first_delay == 0U && sync_delay == 0U);
    if (named("wrap")) {
        now_ms = 0U;
        sys_feed();
        assert(bank.CNT != REFRESH_KEY);
        now_ms = 1U;
        sys_feed();
        assert(bank.CNT == REFRESH_KEY && periodic_refresh_writes == 1U);

        /* A late foreground loop refreshes once and schedules from now. */
        bank.CNT = 123U;
        now_ms = 2501U;
        sys_feed();
        assert(bank.CNT == REFRESH_KEY && periodic_refresh_writes == 2U);
        bank.CNT = 124U;
        sys_feed();
        now_ms = 3500U;
        sys_feed();
        assert(bank.CNT == 124U && periodic_refresh_writes == 2U);
        now_ms = 3501U;
        sys_feed();
        assert(bank.CNT == REFRESH_KEY && periodic_refresh_writes == 3U);
        assert(ext_feed == 6U);
        return 0;
    }
    now_ms = 999; sys_feed();
    assert(bank.CNT != REFRESH_KEY && ext_feed == 1U);
    now_ms = 1000; sys_feed();
    assert(bank.CNT == REFRESH_KEY && periodic_refresh_writes == 1U && ext_feed == 2U);
    now_ms = 1001; sys_feed();
    assert(periodic_refresh_writes == 1U && ext_feed == 3U);
#if CONFIG_LIB_SHELL == 1
    char *args[] = {"WDG", "test"};
    /* A changing counter, not the previously written key, reveals any extra write. */
    bank.CNT = 127U;
    assert(wdg_cmd(2, args) == 0 && periodic_refresh_inhibited);
    assert(bank.CNT == REFRESH_KEY && periodic_refresh_writes == 1U);

    bank.CNT = 126U;
    assert(wdg_cmd(2, args) == -1);
    assert(bank.CNT == 126U);
    now_ms = 3000;
    sys_feed();
    assert(bank.CNT == 126U && periodic_refresh_writes == 1U && ext_feed == 4U);
#endif
#else
    bank.CS = RUN_CS | ACK_CS;
    bank.CNT = 73U;
    sys_init(); sys_feed();
    assert(ready == 1U && ext_init == 1U && ext_feed == 1U);
    assert(config_transactions == 0U && reads == 0U && bank.CNT == 73U);
#if CONFIG_LIB_SHELL == 1
    char *args[] = {"WDG"};
    assert(wdg_cmd(1, args) == 0);
#endif
#endif
    return 0;
}
