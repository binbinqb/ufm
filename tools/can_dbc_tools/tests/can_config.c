/* 在主机上记录驱动交给 SDK 的配置，不访问实际寄存器。 */
#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include "ulp/can.h"

enum {
    CVM_CAN_RX_MB_MAX = 16, CVM_CAN_TX_MB_MAX = 16,
    FLEXCANDRV_CLKSRC_CHICLK, FLEXCANDRV_MB_SIZE_BYTE_8,
    FLEXCANDRV_MSGTYPE_RX, FLEXCANDRV_MSGTYPE_TX, DLC_BYTE_8,
    MESSAGE_BUFFER_CS_CODE_MASK = 15u << 24,
    MESSAGE_BUFFER_CS_RTR_MASK = 1u << 20
};
typedef struct {
    unsigned msgBufId, msgBufLen, msgId, isExtMsgId, msgType, dlc, isFd, intEnable;
    uint32_t individualMask;
} FlexCanDrv_MsgCfgType;
typedef struct {
    unsigned clkSrc, fdEnable, fdISOEnable, fifoEnable, enhancefifoEnable;
    unsigned dmaEnable, msgBufDataLenSel, individualMaskEnable, loopbackEnable;
    unsigned listenMode, busoffIntEnable, errorIntEnable, warningIntEnable, msgNum;
    FlexCanDrv_MsgCfgType *msgCfg;
} FlexCanDrv_ControllerCfgType;
typedef struct {
    struct { unsigned canRamNum; } initHwPar;
} FlexCanDrvType;
static FlexCanDrvType hw;
static struct {
    FlexCanDrvType *drv;
    uint8_t rx_count, tx_count, tx_base;
    uint16_t err_events;
    bool bus_off_reported, err_notify_pending;
    can_rx_handler_t on_rx;
    can_err_handler_t on_err;
} dev = {.drv = &hw};
static uint32_t words_by_mb[16];
static FlexCanDrv_MsgCfgType configured[16];
static int freeze_error, unfreeze_error;
static unsigned clock_hz_test = 80000000;
#define NVIC_DisableIRQ(irq) ((void)0)
#define NVIC_ClearPendingIRQ(irq) ((void)0)
#define NVIC_SetPriority(irq, priority) ((void)0)
#define ClockDrv_GetFreq(clock, bus, hz) (*(hz) = clock_hz_test, true)
#define FlexCanDrv_GetDefaultCfg(cfg) ((void)0)
#define FlexCanDrv_BitTimingCalc(...) ((void)0)
#define FlexCanReg_SetCtrl2Eacen(reg, value) ((void)0)
#define FlexCanDrv_ClearMsgObjFlag(drv, mb) assert((mb) < 16)
#define FlexCanDrv_CfgMsgObj(drv, cfg, mb) (configured[mb] = *(cfg))

static int can_freeze(void) { return freeze_error; }
static int can_unfreeze(void) { return unfreeze_error; }
static uint32_t *can_mb_ptr(unsigned mb)
{
    assert(mb < 16);
    return &words_by_mb[mb];
}

static void FlexCanDrv_Configure(FlexCanDrvType *drv, FlexCanDrv_ControllerCfgType *cfg)
{
    assert(drv == &hw && cfg->msgNum == 17);
    assert(cfg->msgCfg[0].msgBufId == 0 && cfg->msgCfg[0].intEnable);
    for (unsigned i = 1; i < cfg->msgNum; ++i) {
        assert(cfg->msgCfg[i].msgBufId == i + 15);
        assert(cfg->msgCfg[i].msgType == FLEXCANDRV_MSGTYPE_TX);
    }
}

#include "config.inc"

static void expect_failure(const can_cfg_t *cfg)
{
    dev.rx_count = dev.tx_count = 16;
    can_init(cfg);
    assert(!dev.rx_count && !dev.tx_count && !dev.tx_base);
}

int main(void)
{
    can_cfg_t cfg = CAN_CFG_DEF;
    expect_failure(NULL);
    expect_failure(&cfg);
    hw.initHwPar.canRamNum = 1;
    cfg.baud = 999;
    expect_failure(&cfg);
    cfg.baud = 500000;
    clock_hz_test = 0;
    expect_failure(&cfg);
    clock_hz_test = 80000000;
    freeze_error = -1;
    expect_failure(&cfg);
    freeze_error = 0;
    unfreeze_error = -1;
    expect_failure(&cfg);
    unfreeze_error = 0;
    can_init(&cfg);
    assert(dev.rx_count == 16 && dev.tx_count == 16 && dev.tx_base == 16);

    can_filter_t filters[16] = {
        {.cid = 0x123, .msk = CAN_MSK_SID},
        {.cid = CAN_CID_IDE | CAN_CID_RTR | 0x123, .msk = CAN_MSK_IDE | CAN_MSK_RTR | CAN_MSK_EID},
        {.cid = 0x800, .msk = CAN_MSK_EID}
    };
    assert(can_filter(filters, -1) < 0);
    assert(can_filter(filters, 17) < 0);
    assert(can_filter(filters, 16) == 0);
    assert(configured[0].individualMask == 0x1ffc0000 && !configured[0].isExtMsgId);
    assert(configured[1].individualMask == 0xdfffffff && configured[1].isExtMsgId);
    assert(words_by_mb[1] & MESSAGE_BUFFER_CS_RTR_MASK);
    assert(configured[2].isExtMsgId && configured[2].msgId == 0x800);
    assert(can_filter(NULL, 0) == 0 && configured[0].individualMask == 0);
    assert(can_filter(NULL, 1) < 0);
    assert(dev.rx_count == 16 && dev.tx_count == 16);

    freeze_error = -1;
    assert(can_filter(filters, 1) < 0);
    assert(dev.rx_count == 0 && dev.tx_count == 0 && dev.tx_base == 0);
    freeze_error = 0;
    can_init(&cfg);
    assert(dev.rx_count == 16 && dev.tx_count == 16);

    unfreeze_error = -1;
    assert(can_filter(filters, 1) < 0);
    assert(dev.rx_count == 0 && dev.tx_count == 0 && dev.tx_base == 0);
    unfreeze_error = 0;
    return 0;
}
