/**
 * @file app_entry.c
 * @brief Read-only application identity on CAN0; this example owns no load outputs.
 * @details Boot establishes the 120 MHz clock before jumping to APP Reset_Handler.
 *          Startup rebuilds ECC RAM, vectors and C data. Reprogramming an already
 *          running PLL in SystemInit would violate the clock handoff contract.
 * @author binbina <qingbinjia@qq.com>
 */
#include "evb_link.h"
#include "ulp/sys.h"
#include "ulp/wdg.h"
#include "app_diag.h"
#include "boot_version_target.h"
#include "uds_elapsed.h"

/** @brief Deliberately inherit the clock/FPU configuration from this Boot image. */
void SystemInit(void) { }

int main(void)
{
    static UdsType server;
    IsoTp_Params params;
    Mcu_Init(&cvm_mcu);
    if (!evb_media_ready()) {
        for (;;) { __WFI(); }
    }
    time_init();
    if (!wdg_init() || !evb_link_open(&params)) {
        for (;;) { __WFI(); }
    }
    const uint8_t *installed_boot = boot_version_read_installed();
    if (!app_diag_init(&server, &params, ufm_version_record, installed_boot)) {
        for (;;) { __WFI(); }
    }
    uint32_t last = time_now_ms();
    for (;;) {
        uint32_t now = time_now_ms();
        uds_advance_ms(&server, now - last);
        last = now;
        if (evb_link_readonly_ready()) {
            evb_link_poll_rx(&server.isotp);
            Uds_Run(&server);
        } else {
            Uds_Abort(&server);
        }
        wdg_service();
    }
}
