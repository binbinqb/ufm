/**
 * @file    can_config.c
 * @brief   Check the default mailbox layout and filter changes for each CVM0146 driver.
 * @details The host fixture owns the simulated controller and checks SDK inputs only.
 * @par File type
 * Host regression test.
 */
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
    unsigned prescalerDiv, propSeg, phaseSeg1, phaseSeg2, resyncJumpWidth;
} FlexCanDrv_BitTimingType;
static FlexCanDrv_BitTimingType test_timing = {10, 6, 5, 4, 3};
typedef struct {
    FlexCanDrv_BitTimingType bitTiming;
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
#define SYS_PRIORITY_DEF 2
#define NVIC_SetPriority(irq, priority) ((void)0)
#define ClockDrv_GetFreq(clock, bus, hz) (*(hz) = clock_hz_test, true)
#define FlexCanDrv_GetDefaultCfg(cfg) ((void)0)
#define FlexCanDrv_BitTimingCalc(out, ...) (*(out) = test_timing)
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

static unsigned configure_calls;

/* 按非 FIFO 模式展开。期望顺序独立于驱动的分区算法和描述数量。 */
static bool matches_default_layout(const FlexCanDrv_MsgCfgType *table, unsigned count)
{
    static const uint8_t expected[] = {
        0, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    };
    const unsigned slots = sizeof(expected) / sizeof(expected[0]);
    unsigned next = 0;

    if (table == NULL || count == 0 || count > slots)
        return false;
    for (unsigned i = 0; i < count; ++i) {
        const FlexCanDrv_MsgCfgType *cfg = &table[i];
        if (cfg->msgBufLen == 0 || cfg->msgBufLen > slots - next)
            return false;
        if (cfg->msgId != 0 || cfg->individualMask != 0)
            return false;
        if (cfg->isExtMsgId || cfg->isFd || cfg->dlc != DLC_BYTE_8)
            return false;
        for (unsigned offset = 0; offset < cfg->msgBufLen; ++offset) {
            if (cfg->msgBufId + offset != expected[next])
                return false;
            if (next == 0) {
                if (cfg->msgType != FLEXCANDRV_MSGTYPE_RX || !cfg->intEnable)
                    return false;
            } else {
                if (cfg->msgType != FLEXCANDRV_MSGTYPE_TX || cfg->intEnable)
                    return false;
            }
            ++next;
        }
    }
    return next == slots;
}

static void check_layout_examples(void)
{
    FlexCanDrv_MsgCfgType table[3] = {
        {.msgBufLen = 1, .msgType = FLEXCANDRV_MSGTYPE_RX, .dlc = DLC_BYTE_8, .intEnable = true},
        {.msgBufId = 16, .msgBufLen = 16, .msgType = FLEXCANDRV_MSGTYPE_TX, .dlc = DLC_BYTE_8}
    };
    assert(matches_default_layout(table, 2));
    assert(!matches_default_layout(table, 0));
    assert(!matches_default_layout(table, 1));
    table[1].msgBufLen = 0;
    assert(!matches_default_layout(table, 2));
    table[1].msgBufLen = 15;
    assert(!matches_default_layout(table, 2));
    table[1].msgBufLen = 17;
    assert(!matches_default_layout(table, 2));
    table[1].msgBufLen = 16;
    table[1].msgBufId = 15;
    assert(!matches_default_layout(table, 2));
    table[1].msgBufId = 16;
    table[1].intEnable = true;
    assert(!matches_default_layout(table, 2));

    /* 总槽数正确，但第二段 TX 从 MB23 重复开始，末尾漏掉 MB31。 */
    table[1].intEnable = false;
    table[1].msgBufLen = 8;
    table[2] = table[1];
    table[2].msgBufId = 24;
    assert(matches_default_layout(table, 3));
    table[2].msgBufId = 23;
    assert(!matches_default_layout(table, 3));
    table[2].msgBufId = 24;
    table[0].individualMask = 1;
    assert(!matches_default_layout(table, 3));
    table[0].individualMask = 0;
    table[2].isExtMsgId = true;
    assert(!matches_default_layout(table, 3));
}

static void FlexCanDrv_Configure(FlexCanDrvType *drv, FlexCanDrv_ControllerCfgType *cfg)
{
    assert(drv == &hw);
    assert(!cfg->fifoEnable && !cfg->enhancefifoEnable && !cfg->fdEnable);
    assert(cfg->individualMaskEnable);
    assert(cfg->msgBufDataLenSel == FLEXCANDRV_MB_SIZE_BYTE_8);
    /* 只压缩描述表，实际 TX 邮箱仍要逐个检查。 */
    assert(cfg->msgNum == 2);
    assert(cfg->msgCfg[0].msgBufLen == 1);
    assert(cfg->msgCfg[1].msgBufLen == 16);
    assert(matches_default_layout(cfg->msgCfg, cfg->msgNum));
    ++configure_calls;
}

#include "config.inc"

static void expect_failure(const can_cfg_t *cfg, int expected)
{
    dev.rx_count = dev.tx_count = 16;
    assert(can_init(cfg) == expected);
    assert(!dev.rx_count && !dev.tx_count && !dev.tx_base);
}

int main(void)
{
    check_layout_examples();
    can_cfg_t cfg = CAN_CFG_DEF;
    expect_failure(NULL, CAN_INIT_INVALID);
    expect_failure(&cfg, CAN_INIT_NO_RAM);
    hw.initHwPar.canRamNum = 1;
    cfg.baud = 999;
    expect_failure(&cfg, CAN_INIT_INVALID);
    cfg.baud = 1000001;
    expect_failure(&cfg, CAN_INIT_INVALID);
    cfg.baud = 500000;
    clock_hz_test = 0;
    expect_failure(&cfg, CAN_INIT_CLOCK);
    clock_hz_test = 3999999;
    expect_failure(&cfg, CAN_INIT_TIMING);
    clock_hz_test = 80000000;
    test_timing.phaseSeg1 = 33;
    expect_failure(&cfg, CAN_INIT_TIMING);
    test_timing.phaseSeg1 = 5;
    test_timing.resyncJumpWidth = 5;
    expect_failure(&cfg, CAN_INIT_TIMING);
    test_timing.resyncJumpWidth = 3;
    test_timing.propSeg = 0;
    expect_failure(&cfg, CAN_INIT_TIMING);
    test_timing.propSeg = 6;
    assert(configure_calls == 0);
    freeze_error = -1;
    expect_failure(&cfg, CAN_INIT_FREEZE);
    freeze_error = 0;
    unfreeze_error = -1;
    expect_failure(&cfg, CAN_INIT_UNFREEZE);
    unfreeze_error = 0;
    unsigned before = configure_calls;
    assert(can_init(&cfg) == CAN_INIT_OK);
    assert(configure_calls == before + 1);
    assert(dev.rx_count == 16 && dev.tx_count == 16 && dev.tx_base == 16);

    can_filter_t filters[16] = {
        {.cid = 0x123, .msk = CAN_MSK_SID},
        {.cid = CAN_CID_IDE | CAN_CID_RTR | 0x123, .msk = CAN_MSK_IDE | CAN_MSK_RTR | CAN_MSK_EID},
        {.cid = 0x800, .msk = CAN_MSK_EID}
    };
    assert(can_disable_rx() == 0);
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
    assert(can_init(&cfg) == CAN_INIT_OK);
    assert(dev.rx_count == 16 && dev.tx_count == 16);

    unfreeze_error = -1;
    assert(can_filter(filters, 1) < 0);
    assert(dev.rx_count == 0 && dev.tx_count == 0 && dev.tx_base == 0);
    unfreeze_error = 0;
    return 0;
}
