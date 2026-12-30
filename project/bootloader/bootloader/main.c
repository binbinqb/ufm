/**
 * @file main.c
 * @brief Cold-boot selection and foreground update transaction on the isolated EVB.
 * @details Reset -> latch S2 -> full APP qualification -> jump OR maintenance loop.
 *          Shared UDS dispatch -> one retained request -> confirmed pending -> media.
 *          APP requests programming through reset. A committed image accepts hard reset.
 * @author binbina <qingbinjia@qq.com>
 */
#include "board_bsp.h"
#include "boot_target.h"
#include "boot_diag.h"
#include "uds_elapsed.h"
#include "boot_protocol.h"
#include "board_can.h"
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
    bool app_request;
    bool maintenance_strap;
    const bool media_ready = board_bsp_prepare(&app_request, &maintenance_strap);
    if (media_ready && !maintenance_strap && !app_request) {
        valid = boot_image_valid(&boot_target_flash, &length);
        if (valid) {
            boot_target_jump(length);
            valid = false; /* Returning means the last vector check refused the jump. */
        }
    }
    IsoTp_Params params;
    time_init();
    if (!wdg_init()) {
        for (;;) {
            __WFI();
        }
    }
    if (!board_can_open(&params)) {
        for (;;) {
            __WFI();
        }
    }
    boot_protocol_init(&protocol, &boot_target_flash, media_ready && boot_target_write_enabled(), valid);
    if (!boot_diag_init(&server, &params, &protocol, reset_to_app)) {
        for (;;) {
            __WFI();
        }
    }
    if (app_request) {
        boot_diag_app_handoff(&server);
    }
    uint32_t last = time_now_ms();
    for (;;) {
        const uint32_t now = time_now_ms();
        uds_advance_ms(&server, now - last);
        last = now;
        if (!board_can_ready()) {
            boot_diag_revoke(&server);
        } else if (Uds_JobActive(&server)) {
            if (board_can_discard_rx()) {
                Uds_Run(&server);
            } else {
                boot_diag_revoke(&server);
            }
        } else if (board_can_poll_rx(&server.isotp)) {
            Uds_Run(&server);
        } else {
            /* 邮箱覆盖后无法证明组包连续，先关写入资格，再清理旧请求。 */
            boot_diag_revoke(&server);
        }
        wdg_service();
    }
}
