/**
 * @file main.c
 * @brief Application identity and programming handoff on CAN0; this example owns no load outputs.
 * @details Boot establishes the 120 MHz clock before jumping to APP Reset_Handler.
 *          Startup rebuilds ECC RAM, vectors and C data. Reprogramming an already
 *          running PLL in SystemInit would violate the clock handoff contract.
 * @author binbina <qingbinjia@qq.com>
 */
#include "evb_link.h"
#include "ulp/sys.h"
#include "ulp/wdg.h"
#include "app_diag.h"
#include "boot_handoff.h"
#include "boot_version_target.h"
#include "uds_elapsed.h"

/** @brief Deliberately inherit the clock/FPU configuration from this Boot image. */
void SystemInit(void) { }

/** @brief Store the existing Boot request and reset, after confirmed 78. */
static void reset_for_programming(void)
{
    boot_handoff_store(BOOT_HANDOFF_REQUEST);
    __DSB();
    NVIC_SystemReset();
}

int main(void)
{
    static UdsType server;
    IsoTp_Params params;
    Mcu_Init(&cvm_mcu);
    /* 继承 Boot 的时钟，恢复 Cache 和 PFlash 预取后再开放应用通信。 */
    CACHE->CTRL = 0x1C7U;
    SimReg_SetFlashPFlsPfbEn(SIM, 1U);
    __DSB();
    __ISB();
    if (CacheReg_GetCtrlEn(CACHE) == 0U || CacheReg_GetCtrlPfbEn(CACHE) == 0U) {
        for (;;) { __WFI(); }
    }
    if (SimReg_GetFlashPFlsPfbEn(SIM) == 0U || !evb_media_ready()) {
        for (;;) { __WFI(); }
    }
    time_init();
    if (!wdg_init() || !evb_link_open(&params)) {
        for (;;) { __WFI(); }
    }
    const uint8_t *installed_boot = boot_version_read_installed();
    if (!app_diag_init(&server, &params, ufm_version_record, installed_boot,
                       reset_for_programming)) {
        for (;;) { __WFI(); }
    }
    if (installed_boot != NULL && boot_handoff_matches(BOOT_HANDOFF_AVAILABLE)) {
        app_diag_enable_programming(&server);
    }
    boot_handoff_store(0U);
    uint32_t last = time_now_ms();
    for (;;) {
        uint32_t now = time_now_ms();
        uds_advance_ms(&server, now - last);
        last = now;
        if (evb_link_readonly_ready()) {
            if (Uds_JobActive(&server)) {
                if (!evb_link_discard_rx()) {
                    Uds_Abort(&server);
                }
            } else {
                evb_link_poll_rx(&server.isotp);
            }
            Uds_Run(&server);
        } else {
            Uds_Abort(&server);
        }
        wdg_service();
    }
}
