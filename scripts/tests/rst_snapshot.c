/**
 * @file    rst_snapshot.c
 * @brief   Exercise actual CVM0146 startup snapshot and startup call order.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include "ulp/sys.h"
#include "ulp/rst.h"

static unsigned recent_reads[RESETDRV_SOURCE_NUM], sticky_reads[RESETDRV_SOURCE_NUM];
static unsigned stage;
static uint16_t recent_model, sticky_model;
static bool wdg_ok = true;
static jmp_buf stopped;

/* Independent named-source oracle; the values are the fixed expected UFM bits. */
static const struct {
    ResetDrv_SourceType source;
    uint16_t bit;
} expected_sources[] = {
    {RESETDRV_SOURCE_WDG, 0x0001U}, {RESETDRV_SOURCE_SYS, 0x0002U},
    {RESETDRV_SOURCE_LOCKUP, 0x0004U}, {RESETDRV_SOURCE_PIN, 0x0008U},
    {RESETDRV_SOURCE_MDMAP, 0x0010U}, {RESETDRV_SOURCE_PLL_LOSS, 0x0020U},
    {RESETDRV_SOURCE_CMUF, 0x0040U}, {RESETDRV_SOURCE_CMUP, 0x0080U},
    {RESETDRV_SOURCE_CMUS, 0x0100U}, {RESETDRV_SOURCE_FCCU, 0x0200U},
    {RESETDRV_SOURCE_STDBY_EXIT, 0x0400U}, {RESETDRV_SOURCE_FLS_INITIAL, 0x0800U},
    {RESETDRV_SOURCE_LVR, 0x1000U}, {RESETDRV_SOURCE_POR, 0x2000U}
};

static unsigned source_index(ResetDrv_SourceType source)
{
    for (unsigned i = 0; i < sizeof(expected_sources) / sizeof(expected_sources[0]); ++i) {
        if (expected_sources[i].source == source)
            return i;
    }
    assert(false);
    return 0U;
}

bool ResetDrv_IsResetCaused(const ResetDrvType *obj, ResetDrv_SourceType source)
{
    assert(obj == &cvm_mcu.resetDrv);
    assert(stage == 1U);
    unsigned i = source_index(source);
    ++recent_reads[i];
    return (recent_model & expected_sources[i].bit) != 0U;
}

bool ResetDrv_IsResetSticky(const ResetDrvType *obj, ResetDrv_SourceType source)
{
    assert(obj == &cvm_mcu.resetDrv);
    assert(stage == 1U);
    unsigned i = source_index(source);
    ++sticky_reads[i];
    return (sticky_model & expected_sources[i].bit) != 0U;
}

static void check_reads(unsigned expected)
{
    for (unsigned i = 0; i < RESETDRV_SOURCE_NUM; ++i) {
        assert(recent_reads[i] == expected);
        assert(sticky_reads[i] == expected);
    }
}

/* Actual sys_init calls these stubs in the original order. No stub calls RST. */
void Mcu_Init(McuType *obj)
{
    static FtfcRegType flash_bank = {.FSTAT = FTFC_FSTAT_FL_DONE_MASK};
    assert(obj == &cvm_mcu && stage == 0U);
    obj->flashDrv.reg = &flash_bank;
    stage = 1U;
}
void sys_timer_init(void)
{
    assert(stage == 1U);
    check_reads(CONFIG_DRIVER_RST);
    stage = 2U;
}
void __sys_init(void) { assert(stage == 2U); stage = 3U; }
void time_init(void) { assert(stage == 3U); stage = 4U; }
int gpio_init(void) { assert(stage == 4U); stage = 5U; return 0; }
void led_init(void) { assert(stage == 5U); stage = 6U; }
void console_Init(void) { assert(stage == 6U); stage = 7U; }
void shell_Init(void) { assert(stage == 7U); stage = 8U; }
bool wdg_init(void) { assert(stage == 8U); stage = 9U; return wdg_ok; }
void __sys_ready(void) { assert(stage == 9U && wdg_ok); stage = 10U; }
void wdg_service(void) {}
void time_isr(void) {}
void __sys_tick(void) {}
void NVIC_SystemReset(void) { assert(false); }
void host_stop(void) { assert(stage == 9U && !wdg_ok); longjmp(stopped, 1); }

#if CONFIG_DRIVER_RST == 1
static rst_cause_t expected_primary(uint16_t mask)
{
    if ((mask & 0xC000U) != 0U) return RST_CAUSE_UNKNOWN;
    if ((mask & 0x0020U) != 0U) return RST_CAUSE_PLL_LOSS;
    if ((mask & 0x0080U) != 0U) return RST_CAUSE_CMUP;
    if ((mask & 0x0040U) != 0U) return RST_CAUSE_CMUF;
    if ((mask & 0x0100U) != 0U) return RST_CAUSE_CMUS;
    if ((mask & 0x0200U) != 0U) return RST_CAUSE_FCCU;
    if ((mask & 0x0001U) != 0U) return RST_CAUSE_WDG;
    if ((mask & 0x0004U) != 0U) return RST_CAUSE_LOCKUP;
    if ((mask & 0x0002U) != 0U) return RST_CAUSE_SYS;
    if ((mask & 0x0008U) != 0U) return RST_CAUSE_PIN;
    if ((mask & 0x0010U) != 0U) return RST_CAUSE_MDMAP;
    if ((mask & 0x1000U) != 0U) return RST_CAUSE_LVR;
    if ((mask & 0x2000U) != 0U) return RST_CAUSE_POR;
    if ((mask & 0x0400U) != 0U) return RST_CAUSE_STDBY_EXIT;
    if ((mask & 0x0800U) != 0U) return RST_CAUSE_FLS_INITIAL;
    return RST_CAUSE_UNKNOWN;
}

static void test_primary(void)
{
    for (uint32_t mask = 0U; mask < 65536UL; ++mask)
        assert(rst_primary((uint16_t)mask) == expected_primary((uint16_t)mask));
    check_reads(0U);
}
#endif

int main(int argc, char **argv)
{
    assert(argc == 4);
#if CONFIG_DRIVER_RST == 1
    rst_snapshot_t snapshot = {0xAAAAU, 0x5555U};
    assert(!rst_get_snapshot(NULL));
    assert(!rst_get_snapshot(&snapshot));
    assert(snapshot.recent_mask == 0xAAAAU && snapshot.sticky_mask == 0x5555U);
    check_reads(0U);
    if (strcmp(argv[1], "primary") == 0) {
        test_primary();
        return 0;
    }
#endif
    recent_model = (uint16_t)strtoul(argv[2], NULL, 0);
    sticky_model = (uint16_t)strtoul(argv[3], NULL, 0);
    wdg_ok = strcmp(argv[1], "wdg-stop") != 0;

    if (setjmp(stopped) == 0) {
        sys_init();
        assert(wdg_ok && stage == 10U);
    } else {
        assert(!wdg_ok && stage == 9U);
    }
    check_reads(CONFIG_DRIVER_RST);
#if CONFIG_DRIVER_RST == 1
    assert(rst_get_snapshot(&snapshot));
    assert(snapshot.recent_mask == recent_model);
    assert(snapshot.sticky_mask == sticky_model);
    assert(!rst_get_snapshot(NULL));
    recent_model ^= 0x3FFFU;
    sticky_model ^= 0x3FFFU;
    rst_capture_startup();
    rst_snapshot_t repeated;
    assert(rst_get_snapshot(&repeated));
    assert(snapshot.recent_mask == repeated.recent_mask);
    assert(snapshot.sticky_mask == repeated.sticky_mask);
    check_reads(1U);
#endif
    return 0;
}
