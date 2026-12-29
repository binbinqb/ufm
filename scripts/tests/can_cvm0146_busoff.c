/**
 * @file    can_cvm0146_busoff.c
 * @brief   Verify software queue invalidation and driver Bus-Off event ownership.
 * @details Real CAN0-3 drivers, shell, CanIf and buffers run against SDK flag
 *          and mailbox models. A submitted frame is not on-wire evidence.
 * @par File type
 * Host regression test.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-24
 */
#include "ulp/can.h"
#include "shell/cmd.h"
#include "canif.h"
#include <stdio.h>
#include <string.h>

#define BUS_OFF_FLAG FLEXCANDRV_ESR_STATUS_BOFFINT_MASK
#define DONE_FLAG FLEXCANDRV_ESR_STATUS_BOFFDONEINT_MASK
#define ERROR_FLAG FLEXCANDRV_ESR_STATUS_ERRINT_MASK

host_mcu_t cvm_mcu;
FlexCanRegType host_regs[4];
char sys_line[256];
extern cmd_t cmd_can;

#define DECLARE_IRQ(n) void CAN##n##_Error_Handler(void)
DECLARE_IRQ(0); DECLARE_IRQ(1); DECLARE_IRQ(2); DECLARE_IRQ(3);
#ifndef HOST_BASELINE
static void (*const error_irq[])(void) = {
    CAN0_Error_Handler, CAN1_Error_Handler, CAN2_Error_Handler, CAN3_Error_Handler
};
#endif
static const can_bus_t *const buses[] = {&can0, &can1, &can2, &can3};
static FlexCanDrvType *const devices[] = {
    &cvm_mcu.flexCanDrv0, &cvm_mcu.flexCanDrv1,
    &cvm_mcu.flexCanDrv2, &cvm_mcu.flexCanDrv3
};

typedef struct {
    uint32_t flags, cleared;
    uint16_t details;
    unsigned reads, writes, submissions, callbacks;
    uint8_t sent[8];
    bool offline, late_busoff;
} host_port_t;

static host_port_t model[4];
static canif_channel_t channels[4];
static unsigned port;
static uint32_t irq_mask;
#ifndef HOST_BASELINE
static can_status_t callback_status;
#endif

static void require(bool condition, const char *why)
{
    if (!condition) {
        fprintf(stderr, "CAN%u: %s\n", port, why);
        exit(1);
    }
}

static unsigned index_of(const FlexCanDrvType *drv)
{
    for (unsigned i = 0; i < 4; ++i) {
        if (devices[i] == drv)
            return i;
    }
    abort();
}

uint32_t host_irq_get(void) { return irq_mask; }
void host_irq_disable(void) { irq_mask = 1U; }
void host_irq_restore(uint32_t mask) { irq_mask = mask; }

bool ClockDrv_GetFreq(const int *clock, int source, uint32_t *hz)
{
    require(clock == &cvm_mcu.clockDrv && source == CLOCKDRV_APB, "clock source");
    *hz = 48000000U;
    return true;
}
void NVIC_EnableIRQ(IRQn_Type irq) { (void)irq; }
void NVIC_DisableIRQ(IRQn_Type irq) { (void)irq; }
void NVIC_ClearPendingIRQ(IRQn_Type irq) { (void)irq; }
void NVIC_SetPriority(IRQn_Type irq, unsigned priority) { (void)irq; (void)priority; }
void FlexCanDrv_GetDefaultCfg(FlexCanDrv_ControllerCfgType *cfg) { memset(cfg, 0, sizeof(*cfg)); }
void FlexCanDrv_BitTimingCalc(FlexCanDrv_BitTimingType *timing, uint32_t hz, uint32_t baud,
                             uint16_t sample, uint16_t sjw, uint8_t fd)
{
    (void)hz; (void)baud; (void)sample; (void)sjw; (void)fd;
    *timing = (FlexCanDrv_BitTimingType){
        .prescalerDiv = 6, .propSeg = 6, .phaseSeg1 = 5, .phaseSeg2 = 4, .resyncJumpWidth = 3
    };
}

void FlexCanDrv_Configure(FlexCanDrvType *drv, const FlexCanDrv_ControllerCfgType *cfg)
{
    unsigned ch = index_of(drv);
    require(cfg->msgNum > 0, "no configured mailbox");
    model[ch].flags = 0;
    model[ch].details = 0;
    model[ch].offline = false;
}

void FlexCanDrv_GetErrorStatusFlag(FlexCanDrvType *drv, FlexCanDrv_ErrStatusType *status)
{
    host_port_t *hw = &model[index_of(drv)];
#ifndef HOST_BASELINE
    require(irq_mask == 1U, "ESR observation outside critical section");
#endif
    memset(status, 0, sizeof(*status));
    if (hw->offline)
        status->fltConfSts = FLEXCANDRV_FLTCONFSTS_BUSOFF;
    status->busOffInt = (hw->flags & BUS_OFF_FLAG) != 0;
    status->busOffDoneInt = (hw->flags & DONE_FLAG) != 0;
    status->errInt = (hw->flags & ERROR_FLAG) != 0;
    status->bit1Err = (hw->details & CAN_ERR_BIT1) != 0;
    status->bit0Err = (hw->details & CAN_ERR_BIT0) != 0;
    status->ackErr = (hw->details & CAN_ERR_ACK) != 0;
    status->crcErr = (hw->details & CAN_ERR_CRC) != 0;
    status->formErr = (hw->details & CAN_ERR_FORM) != 0;
    status->stuffErr = (hw->details & CAN_ERR_STUFF) != 0;
    hw->details = 0; /* ESR1 read consumes six classic error detail bits. */
    ++hw->reads;
    /* An asynchronous hardware edge after sampling is not in the returned snapshot. */
    if (hw->late_busoff) {
        hw->flags |= BUS_OFF_FLAG | DONE_FLAG;
        hw->late_busoff = false;
    }
}

void FlexCanDrv_ClearErrStatusFlag(FlexCanDrvType *drv, uint32_t mask)
{
    host_port_t *hw = &model[index_of(drv)];
#ifndef HOST_BASELINE
    require(irq_mask == 1U, "W1C outside critical section");
    require(mask != FLEXCANDRV_ERR_STATUS_MASK_ALL, "blanket W1C");
#endif
    require(mask != 0, "empty W1C");
    hw->flags &= ~mask;
    hw->cleared |= mask;
    ++hw->writes;
}

uint8_t FlexCanDrv_GetMsgObjFlag(FlexCanDrvType *drv, uint8_t mb)
{ (void)drv; (void)mb; return 0; }
void FlexCanDrv_ClearMsgObjFlag(FlexCanDrvType *drv, uint8_t mb)
{ (void)drv; (void)mb; }
void FlexCanDrv_GetRxMsg(FlexCanDrvType *drv, FlexCanDrv_MsgObjType *frame)
{ (void)drv; (void)frame; abort(); }
void FlexCanDrv_CfgMsgObj(FlexCanDrvType *drv, const FlexCanDrv_MsgCfgType *cfg, uint8_t mb)
{ (void)drv; (void)cfg; (void)mb; }
void FlexCanDrv_SetTxMsg(FlexCanDrvType *drv, FlexCanDrv_MsgObjType *frame)
{
    host_port_t *hw = &model[index_of(drv)];
    require(hw->submissions < sizeof(hw->sent), "unexpected additional submission");
    hw->sent[hw->submissions++] = frame->data[0];
}
uint8_t FlexCanDrv_AbortPendingTxMsg(FlexCanDrvType *drv, FlexCanDrv_MsgObjType *frame)
{ (void)drv; (void)frame; abort(); }
int xtoi(const char *s, int *v) { (void)s; (void)v; abort(); }
int cmd_is_repeated(void) { abort(); }
uint32_t time_now_ms(void) { return 1U; }
int in_list_str(const char *key, const char *const names[], int count)
{
    for (int i = 0; i < count; ++i) {
        if (!strcmp(key, names[i]))
            return i;
    }
    return -1;
}

static void bind_all(void)
{
    const can_cfg_t cfg = CAN_CFG_DEF;
    for (unsigned i = 0; i < 4; ++i) {
        devices[i]->flexCanReg = &host_regs[i];
        devices[i]->initHwPar.canRamNum = 1;
        buses[i]->init(&cfg);
        channels[i].bus = buses[i];
        channels[i].channel = (uint8_t)i;
    }
    require(canif_init(channels, 4, NULL, 0) == 0, "CanIf initialization");
    canif_status_run();
}

static void set_mailboxes_busy(unsigned ch, bool busy)
{
    uint32_t code = 0x8U;
    if (busy)
        code = 0xCU;
    for (unsigned mb = 16; mb < 32; ++mb)
        host_regs[ch].MSGBUF[4U * mb] = code << 24;
}

static void enqueue(unsigned ch, uint8_t value)
{
    can_msg_t msg = {.id = 0x123, .dlc = 1, .data = {value}};
    require(canif_send(ch, &msg) == CANIF_TX_ACCEPTED, "TX admission");
}

static void short_busoff(void)
{
    model[port].flags |= BUS_OFF_FLAG | DONE_FLAG;
    model[port].offline = false;
}

/* S is pending before the fault. P is an unaffected peer, N is a new request. */
static void check_queue(const char *scenario)
{
    host_port_t *hw = &model[port];
    unsigned peer = (port + 1U) % 4U;
    bool normal = !strcmp(scenario, "normal");
    bool persistent = !strcmp(scenario, "persistent");
    bool after = !strcmp(scenario, "after-status");
    set_mailboxes_busy(port, true);
    enqueue(port, 'S');
    canif_tx_run();
    require(channels[port].tx_busy && !hw->submissions, "BUSY must retain S");
    if (!normal) {
        if (persistent) {
            short_busoff();
            hw->offline = true;
        } else if (!after) {
            short_busoff();
        }
    }
    canif_status_run();
    if (after)
        short_busoff();
    enqueue(peer, 'P');
    set_mailboxes_busy(port, false);
    canif_tx_run();
    require(model[peer].submissions == 1U && model[peer].sent[0] == 'P', "peer affected");
    if (normal) {
        require(hw->submissions == 1U && hw->sent[0] == 'S', "normal S missing");
    } else {
        require(!hw->submissions && channels[port].tx_drop == 1U, "old S escaped or was not counted");
        require(!channels[port].tx_busy && !can_tx_count(&channels[port].tx_buf), "old queue retained");
        if (persistent) {
            can_msg_t rejected = {.id = 0x123};
            require(canif_send(port, &rejected) == CANIF_TX_OFFLINE, "offline accepted request");
        }
        hw->offline = false;
        canif_status_run();
    }
    enqueue(port, 'N');
    canif_tx_run();
    unsigned count = 1U;
    if (normal)
        count = 2U;
    require(hw->submissions == count, "duplicate or absent submission");
    require(hw->sent[count - 1U] == 'N', "new N not submitted");
}

#ifndef HOST_BASELINE
static can_status_t status(void)
{
    can_status_t out;
    require(buses[port]->status(&out) == 0, "status failed");
    require(irq_mask == 0, "status left IRQs disabled");
    return out;
}

static void err_callback(const can_bus_t *bus, const can_status_t *out)
{
    require(bus == buses[port], "wrong error callback instance");
    require(irq_mask == 0, "callback inside masked section");
    callback_status = *out;
    ++model[port].callbacks;
}

/** @brief Six classic CAN error details are read-to-clear; ERRINT is W1C. */
#define DETAIL_EVENTS (CAN_ERR_BIT1 | CAN_ERR_BIT0 | CAN_ERR_ACK | CAN_ERR_CRC | \
                       CAN_ERR_FORM | CAN_ERR_STUFF)

static void inject_detail(host_port_t *hw, uint16_t events)
{
    hw->details |= events;
    hw->flags |= ERROR_FLAG;
}

static void check_error_detail(const char *scenario)
{
    host_port_t *hw = &model[port];
    const can_bus_t *bus = buses[port];
    require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_callback) == 0, "ERR registration");
    inject_detail(hw, DETAIL_EVENTS);
    if (!strcmp(scenario, "detail-shell")) {
        char channel_name[] = {(char)('0' + port), 0};
        char *select_bus[] = {"can", "bus", channel_name};
        char *command[] = {"can", "status"};
        cmd_can.func(3, select_bus);
        cmd_can.func(2, command);
        cmd_can.func(2, command);
    } else if (!strcmp(scenario, "detail-batch")) {
        enqueue(port, 'D');
        canif_tx_run();
        require(hw->submissions == 1U, "batch did not reach driver");
    } else {
        require((status().events & DETAIL_EVENTS) == DETAIL_EVENTS, "poll lost detail");
    }
    require(hw->details == 0 && (hw->flags & ERROR_FLAG) != 0, "incorrect read-clear model");
    require(hw->callbacks == 0, "foreground delivered IRQ callback");
    if (!strcmp(scenario, "detail-clear")) {
        require(bus->ioctl(CAN_IOCTL_CLEAR_ERR) == 0, "clear pending detail");
        require(!status().events, "clear retained diagnostic events");
        error_irq[port]();
        require(!hw->callbacks, "clear retained pending callback");
        return;
    }
    if (!strcmp(scenario, "detail-rebind")) {
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, (can_err_handler_t)NULL) == 0, "unsubscribe");
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_callback) == 0, "resubscribe");
        error_irq[port]();
        require(!hw->callbacks, "new subscriber received old detail");
        inject_detail(hw, CAN_ERR_ACK);
        error_irq[port]();
        require(hw->callbacks == 1U, "new subscriber missed new detail");
        return;
    }

    error_irq[port]();
    require(hw->callbacks == 1U, "polled read-clear detail lost before ISR");
    require((callback_status.events & DETAIL_EVENTS) == DETAIL_EVENTS, "callback lost detail bits");
    require(!(hw->flags & ERROR_FLAG), "ISR did not clear error interrupt");
    error_irq[port]();
    require(hw->callbacks == 1U, "empty ISR repeated historical callback");
    status();
    error_irq[port]();
    require(hw->callbacks == 1U, "empty status replayed history");

    /* The event bit is already latched in history; a new ACK must still notify. */
    inject_detail(hw, CAN_ERR_ACK);
    status();
    error_irq[port]();
    require(hw->callbacks == 2U, "second same-type interrupt lost");
    error_irq[port]();
    require(hw->callbacks == 2U, "second interrupt repeated");
}

static void check_generation(const char *scenario)
{
    host_port_t *hw = &model[port];
    const can_bus_t *bus = buses[port];
    uint32_t old = status().bus_off_generation;
    uint32_t next = old + 1U;
    if (!strcmp(scenario, "wrap")) {
        /* Seed the consumer one unsigned step behind zero; a real driver remains at zero. */
        require(old == 0U, "unexpected initial driver generation");
        channels[port].bus_off_generation = UINT32_MAX;
        enqueue(port, 'S');
        canif_tx_run();
        require(!hw->submissions && channels[port].tx_drop == 1U, "wrapped consumer failed");
        enqueue(port, 'N');
        canif_tx_run();
        require(hw->submissions == 1U && hw->sent[0] == 'N', "same wrapped generation dropped");
        return;
    }
    if (!strcmp(scenario, "batch")) {
        for (unsigned i = 0; i < 4; ++i)
            model[i].reads = 0;
        enqueue(port, 'S');
        enqueue(port, 'N');
        canif_tx_run();
        require(hw->reads == 1U && hw->submissions == 2U, "not one status per nonempty batch");
        for (unsigned i = 0; i < 4; ++i) {
            if (i != port)
                require(model[i].reads == 0U, "empty peer polled");
        }
        canif_tx_run();
        require(hw->reads == 1U, "empty batch polled");
        return;
    }
    if (!strcmp(scenario, "late-clear") || !strcmp(scenario, "late-isr")) {
        hw->flags = ERROR_FLAG;
        hw->details = CAN_ERR_ACK;
        hw->late_busoff = true;
        if (!strcmp(scenario, "late-isr")) {
            require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_callback) == 0, "ERR registration");
            error_irq[port]();
            require(hw->callbacks == 1U, "initial error callback absent");
            require(callback_status.bus_off_generation == old, "late edge included in old snapshot");
        } else {
            require(bus->ioctl(CAN_IOCTL_CLEAR_ERR) == 0, "clear failed");
        }
        require((hw->flags & BUS_OFF_FLAG) != 0, "late Bus-Off W1C consumed");
        require((hw->cleared & BUS_OFF_FLAG) == 0, "late edge blindly acknowledged");
        require(status().bus_off_generation == next, "late event lost");
        if (!strcmp(scenario, "late-isr")) {
            error_irq[port]();
            require(hw->callbacks == 2U, "late event callback absent");
        }
        require(status().bus_off_generation == next, "late event counted again");
        return;
    }

    bool subscribed = !strcmp(scenario, "poll-then-isr") ||
                      !strcmp(scenario, "isr-then-poll") || !strcmp(scenario, "clear-subscribed");
    if (subscribed)
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_callback) == 0, "ERR registration");
    enqueue(port, 'S');
    short_busoff();
    if (!strcmp(scenario, "isr-then-poll")) {
        error_irq[port]();
        require(hw->callbacks == 1U && callback_status.bus_off_generation == next, "ISR event lost");
    }
    if (!strcmp(scenario, "shell")) {
        char channel_name[] = {(char)('0' + port), 0};
        char *select_bus[] = {"can", "bus", channel_name};
        char *command[] = {"can", "status"};
        cmd_can.func(3, select_bus);
        cmd_can.func(2, command);
        cmd_can.func(2, command);
    }
    if (!strcmp(scenario, "clear-before-poll") || !strcmp(scenario, "clear-subscribed")) {
        require(bus->ioctl(CAN_IOCTL_CLEAR_ERR) == 0, "explicit clear failed");
        require(!status().events, "diagnostic latch not cleared");
    }
    require(status().bus_off_generation == next, "event not observed");
    require(status().bus_off_generation == next, "event counted twice");
    if (!strcmp(scenario, "poll-then-isr")) {
        require((hw->flags & BUS_OFF_FLAG) != 0, "foreground stole pending IRQ event");
        error_irq[port]();
        require(hw->callbacks == 1U && callback_status.bus_off_generation == next, "IRQ callback lost");
        require((hw->flags & BUS_OFF_FLAG) == 0, "IRQ failed to acknowledge event");
        require(status().bus_off_generation == next, "ISR counted already observed event twice");
    }
    if (!strcmp(scenario, "reinit")) {
        const can_cfg_t cfg = CAN_CFG_DEF;
        bus->init(&cfg);
        require(status().bus_off_generation == next, "reinit changed observed generation");
    }
    canif_status_run();
    require(!can_tx_count(&channels[port].tx_buf), "diagnostic observation consumed CanIf generation");
    enqueue(port, 'N');
    canif_tx_run();
    require(hw->submissions == 1U && hw->sent[0] == 'N', "new frame dropped in same generation");
    short_busoff();
    if (subscribed)
        error_irq[port]();
    require(status().bus_off_generation == next + 1U, "second event not distinguished");
}
#endif

int main(int argc, char **argv)
{
    if (argc != 3 || atoi(argv[1]) < 0 || atoi(argv[1]) > 3)
        return 2;
    port = (unsigned)atoi(argv[1]);
    bind_all();
    if (!strcmp(argv[2], "normal") || !strcmp(argv[2], "persistent") ||
        !strcmp(argv[2], "between-samples") || !strcmp(argv[2], "after-status")) {
        check_queue(argv[2]);
    } else {
#ifndef HOST_BASELINE
        if (!strncmp(argv[2], "detail-", 7))
            check_error_detail(argv[2]);
        else
            check_generation(argv[2]);
#else
        return 2;
#endif
    }
    puts("PASS");
    return 0;
}
