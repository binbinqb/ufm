/**
 * @file main.c
 * @brief Cold-boot selection and foreground update transaction on the isolated EVB.
 * @details Reset -> latch S2 -> full APP qualification -> jump OR maintenance loop.
 *          Shared UDS dispatch -> one retained request -> confirmed pending -> media.
 *          APP requests programming through reset. A committed image accepts hard reset.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_target.h"
#include "boot_diag.h"
#include "uds_elapsed.h"
#include "boot_protocol.h"
#include "evb_link.h"
#include "ulp/sys.h"
#include "ulp/wdg.h"

static UdsType server;
static boot_protocol_t protocol;

/** @brief Reset only after a committed image and confirmed 51 01. */
static void reset_to_app(void)
{
    NVIC_SystemReset();
}

int main(void)
{
    uint32_t length = 0U;
    bool valid = false;
    Mcu_Init(&cvm_mcu);
    const bool app_request = boot_target_take_request();
    const bool maintenance_strap = boot_target_strap();
    /* A physically requested recovery must stay accessible even if reading a
     * damaged image would fault. Never advertise an unverified old image. */
    /* 先锁存 S2，再关闭两条预取路径。配置异常时只提供诊断。 */
    CACHE->CTRL = 0U;
    SimReg_SetFlashPFlsPfbEn(SIM, 0U);
    __DSB();
    __ISB();
    bool media_ready = evb_media_ready();
    if (CacheReg_GetCtrlEn(CACHE) != 0U || CacheReg_GetCtrlPfbEn(CACHE) != 0U) {
        media_ready = false;
    }
    if (SimReg_GetFlashPFlsPfbEn(SIM) != 0U) {
        media_ready = false;
    }
    if (media_ready && !maintenance_strap && !app_request) {
        valid = boot_image_valid(&boot_target_flash, &length);
        if (valid) {
            boot_target_jump(length);
            valid = false; /* Returning means the last vector check refused the jump. */
        }
    }
    IsoTp_Params params;
    time_init();
    if (!wdg_init() || !evb_link_open(&params)) {
        for (;;) { __WFI(); }
    }
    boot_protocol_init(&protocol, &boot_target_flash, media_ready && boot_target_write_enabled(), valid);
    if (!boot_diag_init(&server, &params, &protocol, reset_to_app)) {
        for (;;) { __WFI(); }
    }
    if (app_request) {
        boot_diag_app_handoff(&server);
    }
    uint32_t last = time_now_ms();
    for (;;) {
        const uint32_t now = time_now_ms();
        uds_advance_ms(&server, now - last);
        last = now;
        if (!evb_link_readonly_ready()) {
            boot_diag_revoke(&server);
        } else if (Uds_JobActive(&server)) {
            if (evb_link_discard_rx()) {
                Uds_Run(&server);
            } else {
                boot_diag_revoke(&server);
            }
        } else {
            evb_link_poll_rx(&server.isotp);
            Uds_Run(&server);
        }
        wdg_service();
    }
}
