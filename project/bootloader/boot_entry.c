/**
 * @file boot_entry.c
 * @brief Cold-boot selection and foreground update transaction on the isolated EVB.
 * @details Reset -> latch S2 -> full APP qualification -> jump OR maintenance loop.
 *          One retained reply -> ISO-TP submission -> next request or bounded job step.
 *          No automatic jump or remote reset after an update: release S2 and reset.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_target.h"
#if UFM_EVB_FLASH_BENCH == 1
#include "boot_timing.h"
#include "boot_protocol.h"
#else
#include "boot_diag.h"
#include "boot_version_target.h"
#include "uds_elapsed.h"
#endif
#include "evb_link.h"
#include "ulp/sys.h"
#include "ulp/wdg.h"



#if UFM_EVB_FLASH_BENCH == 1
static IsoTpType engineering_link;
static boot_protocol_t protocol;
static boot_reply_t reply;
static uint8_t pdu[EVB_RX_PDU_LIMIT];
static uint16_t deferred_len;
static uint32_t last_pending_ms;
static unsigned completed_steps;

static void response_pending(uint8_t sid)
{
    reply.bytes[0] = 0x7FU;
    reply.bytes[1] = sid;
    reply.bytes[2] = 0x78U;
    reply.len = 3U;
}

/* Receive -> pending SF -> process copied 0x36 exactly once -> final SF.
 * 0x34 and 0x37 already produce an initial pending reply in the protocol core. */
static void step_requests(void)
{
    if (deferred_len != 0U) {
        boot_protocol_request(&protocol, pdu, deferred_len, &reply);
        deferred_len = 0U;
        return;
    }
    if (protocol.state == BOOT_ERASE || protocol.state == BOOT_VERIFY) {
        const boot_state_t state = protocol.state;
        const uint32_t now = time_now_ms();
        boot_protocol_poll(&protocol, &reply);
        ++completed_steps;
        if (reply.len == 0U && boot_pending_due(now, last_pending_ms, completed_steps, state == BOOT_ERASE)) {
            if (state == BOOT_ERASE) {
                response_pending(0x34U);
            } else {
                response_pending(0x37U);
            }
        }
        return;
    }
    bool functional = false;
    uint16_t length = 0U;
    if (IsoTp_Receive(&engineering_link, &functional, pdu, EVB_RX_PDU_LIMIT, &length) != ISOTP_RET_OK) {
        return;
    }
    if (functional) {
        return;
    }
    if (length == 0U) {
        return;
    }
    if (pdu[0] == 0x36U && protocol.state == BOOT_DOWNLOAD) {
        deferred_len = length;
        response_pending(0x36U);
        return;
    }
    boot_protocol_request(&protocol, pdu, length, &reply);
}

#endif /* Engineering-only legacy writer. */

int main(void)
{
    uint32_t length = 0U;
    bool valid = false;
    Mcu_Init(&cvm_mcu);
    const bool maintenance_strap = boot_target_strap();
    /* A physically requested recovery must stay accessible even if reading a
     * damaged image would fault. Never advertise an unverified old image. */
    const bool media_ready = evb_media_ready();
    if (media_ready && !maintenance_strap) {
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
#if UFM_EVB_FLASH_BENCH == 1
    boot_protocol_init(&protocol, &boot_target_flash, media_ready && boot_target_write_enabled(), valid);
    if (IsoTp_Init(&engineering_link, &params) != ISOTP_RET_OK) {
        for (;;) { __WFI(); }
    }
    for (;;) {
        evb_link_poll_rx(&engineering_link);
        IsoTp_Poll(&engineering_link);
        if (reply.len == 0U) {
            step_requests();
        }
        if (reply.len != 0U && IsoTp_Send(&engineering_link, reply.bytes, reply.len) == ISOTP_RET_OK) {
            if (reply.len == 3U && reply.bytes[0] == 0x7FU && reply.bytes[2] == 0x78U) {
                last_pending_ms = time_now_ms();
                completed_steps = 0U;
            }
            reply.len = 0U;
        }
        wdg_service();
    }
#else
    static UdsType server;
    /* The maintenance path does not read an unqualified APP version record. */
    if (!boot_diag_init(&server, &params, valid, ufm_version_record, NULL)) {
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
#endif
}
