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
#include <string.h>

/** @brief Deliberately inherit the clock/FPU configuration from this Boot image. */
void SystemInit(void) { }

static uint8_t app_reply(const uint8_t *pdu, uint16_t count, uint8_t out[8])
{
    const uint8_t version[] = {0x62, 0xF1, 0x89, 0xA0, 1, 0, 0};
    if (count == 3U && pdu[0] == 0x22U && pdu[1] == 0xF1U && pdu[2] == 0x89U) {
        memcpy(out, version, sizeof(version));
        return sizeof(version);
    }
    out[0] = 0x7FU;
    out[1] = pdu[0];
    out[2] = 0x11U;
    if (pdu[0] == 0x22U) {
        out[2] = 0x31U;
        if (count != 3U) {
            out[2] = 0x13U;
        }
    }
    return 3U;
}

int main(void)
{
    static uint8_t pdu[EVB_RX_PDU_LIMIT];
    uint8_t reply[8];
    uint8_t pending = 0U;
    Mcu_Init(&cvm_mcu);
    if (!evb_media_ready()) {
        for (;;) { __WFI(); }
    }
    time_init();
    if (!wdg_init() || !evb_link_start()) {
        for (;;) { __WFI(); }
    }
    for (;;) {
        evb_link_poll();
        if (pending == 0U) {
            uint16_t length = evb_link_receive(pdu);
            if (length != 0U) {
                pending = app_reply(pdu, length, reply);
            }
        }
        if (pending != 0U && evb_link_send(reply, pending)) {
            pending = 0U;
        }
        wdg_service();
    }
}
