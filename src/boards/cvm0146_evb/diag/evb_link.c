/**
 * @file evb_link.c
 * @brief Bind one foreground ISO-TP endpoint to the independent CVM0146 EVB.
 * @details CAN0 polling -> physical frame filter -> caller-owned ISO-TP.
 *          The UDS core owns Poll/Receive for normal read-only diagnostics.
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
    const int result = can0.ioctl(CAN_IOCTL_TX0, &frame);
#if UFM_EVB_FLASH_BENCH != 1
    /* Only a known unaccepted busy mailbox permits retrying a read-only reply. */
    if (result == CAN_SEND_BUSY) {
        return ISOTP_RET_INPROGRESS;
    }
#endif
    if (result != CAN_SEND_OK) {
        return ISOTP_RET_ERROR;
    }
    return ISOTP_RET_OK;
}

bool evb_link_confirm_tx(void)
{
    /* EVB CAN0 轮询模式，驱动固定分配前 16 个 RX 邮箱。
     * TX0 每次提交前清除本邮箱完成位，等待期间禁止提交下一帧。 */
    const uint8_t tx0 = 16U;
    const uint32_t start = time_now_ms();
    while (time_now_ms() - start < 50U) {
        if (!evb_link_readonly_ready()) {
            return false;
        }
        if (FlexCanDrv_GetMsgObjFlag(&cvm_mcu.flexCanDrv0, tx0) != 0U) {
            return true;
        }
    }
    return false;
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

bool evb_link_open(IsoTp_Params *params)
{
    if (params == NULL) {
        return false;
    }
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
    *params = cfg;
    return true;
}

bool evb_link_readonly_ready(void)
{
    static uint32_t last_generation;
    static bool was_offline;
    can_status_t status;
    bool discontinuous = false;
    if (can0.status(&status) != 0) {
        was_offline = true;
        return false;
    }
    if (status.state == CAN_NODE_BUS_OFF) {
        was_offline = true;
        return false;
    }
    if (status.bus_off_generation != last_generation || was_offline) {
        discontinuous = true;
        last_generation = status.bus_off_generation;
        /* A complete frame or pending response from the old epoch is stale.
         * Do not imply cancellation of a frame already submitted to TX0. */
        was_offline = can0.ioctl(CAN_IOCTL_FLUSH_RX0) != 0;
    }
    return !discontinuous;
}

bool evb_link_discard_rx(void)
{
    return can0.ioctl(CAN_IOCTL_FLUSH_RX0) == 0;
}

void evb_link_poll_rx(IsoTpType *link)
{
    can_msg_t frame;
    for (unsigned i = 0; i < 8U; ++i) {
        if (can0.recv(&frame) != 0) {
            break;
        }
        if (frame.id != DIAG_REQUEST || frame.ide != 0U || frame.rtr != 0U) {
            continue;
        }
        IsoTp_HandleIncomingCanMsg(link, frame.id, frame.data, frame.dlc);
    }
}
