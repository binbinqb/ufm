/**
 * @file evb_link.c
 * @brief Bind one foreground ISO-TP endpoint to the independent CVM0146 EVB.
 * @details CAN0 polling -> physical frame filter -> ISO-TP -> caller's PDU.
 *          No CanIf ISR competes for these mailboxes. No application bus or loads.
 * @author binbina <qingbinjia@qq.com>
 */
#include "evb_link.h"
#include "board_cfg.h"
#include "isotp.h"
#include "ulp/sys.h"
#include "ulp/can.h"
#include <string.h>

#define DIAG_REQUEST  (0x7E0U) /**< Physical tester to target. */
#define DIAG_RESPONSE (0x7E8U) /**< Physical target to tester. */

static IsoTpType link;
static uint8_t rx[EVB_RX_PDU_LIMIT];
static uint8_t tx[8];
static uint32_t previous_tick;
static int64_t elapsed_ms;

static int64_t link_time(void)
{
    const uint32_t now = time_now_ms();
    elapsed_ms += (uint32_t)(now - previous_tick);
    previous_tick = now;
    return elapsed_ms;
}

static int8_t send_frame(uint32_t id, const uint8_t *data, uint8_t size)
{
    can_msg_t frame = {0};
    if (id != DIAG_RESPONSE || size > sizeof(frame.data)) {
        return ISOTP_RET_ERROR;
    }
    frame.id = id;
    frame.dlc = size;
    memcpy(frame.data, data, size);
    if (can0.ioctl(CAN_IOCTL_TX0, &frame) != CAN_SEND_OK) {
        return ISOTP_RET_ERROR;
    }
    return ISOTP_RET_OK;
}

bool evb_media_ready(void)
{
    /* Same non-clearing startup admission as sys_cvm0146.c. The public
     * Flash driver has no load-status API; use the named read-only SDK accessors. */
    if (FtfcReg_GetFstatFlDone(cvm_mcu.flashDrv.reg) == 0U) {
        return false;
    }
    if (FtfcReg_GetFstatFlErrF(cvm_mcu.flashDrv.reg) != 0U) {
        return false;
    }
    return FtfcReg_GetFstatCcif(cvm_mcu.flashDrv.reg) != 0U;
}

bool evb_link_start(void)
{
    const can_filter_t filter = { DIAG_REQUEST, CAN_MSK_IDE | CAN_MSK_RTR | 0x7FFU };
    const IsoTp_Params cfg = {
        .framePadding = true, .blockSize = 1U, .recvPhysId = DIAG_REQUEST,
        .recvFuncId = 0x7DFU, .sendid = DIAG_RESPONSE,
        .sendBuf = tx, .sendBufSize = sizeof(tx),
        .recvBuf = rx, .recvBufSize = sizeof(rx),
        .sendCanMsg = send_frame, .getTimeMs = link_time
    };

    if (evb_can_init(1U) != 0 || can0.filt(&filter, 1) != 0) {
        return false;
    }
    previous_tick = time_now_ms();
    return IsoTp_Init(&link, &cfg) == ISOTP_RET_OK;
}

void evb_link_poll(void)
{
    can_msg_t frame;
    for (unsigned i = 0; i < 8U; ++i) {
        if (can0.recv(&frame) != 0) {
            break;
        }
        if (frame.id != DIAG_REQUEST || frame.ide != 0U || frame.rtr != 0U) {
            continue;
        }
        IsoTp_HandleIncomingCanMsg(&link, frame.id, frame.data, frame.dlc);
    }
    IsoTp_Poll(&link);
}

uint16_t evb_link_receive(uint8_t out[EVB_RX_PDU_LIMIT])
{
    bool functional = false;
    uint16_t length = 0U;
    if (IsoTp_Receive(&link, &functional, out, EVB_RX_PDU_LIMIT, &length) != ISOTP_RET_OK) {
        return 0U;
    }
    if (functional) {
        return 0U;
    }
    return length;
}

bool evb_link_send(const uint8_t *data, uint8_t size)
{
    return IsoTp_Send(&link, data, size) == ISOTP_RET_OK;
}
