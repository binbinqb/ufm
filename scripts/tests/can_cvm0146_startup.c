/**
 * @file    can_cvm0146_startup.c
 * @brief   Drive the four real CAN buses and the registered CAN shell command on Host.
 * @details All observations use public calls, IRQ entries or the CPU/SDK boundary.
 * @par File type
 * Host regression test.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */
/*
 * run_case -> can_bus_t.init/status/ioctl, or cmd_can.func -> real command.
 * The SDK model controls clock availability, register RAM and one pending frame.
 * The IRQ model tracks enable/disable. Explicit IRQ entries check callback delivery.
 * Python checks the text printed by the registered shell command, not its C return.
 */
#include "ulp/can.h"
#include "shell/cmd.h"
#include "canif.h"
#include <stdio.h>
#include <string.h>

host_mcu_t cvm_mcu;
FlexCanRegType host_regs[4];
char sys_line[256];
extern cmd_t cmd_can;

#define DECLARE_IRQS(n) \
    void CAN##n##_ORed_0_15_MB_Handler(void); \
    void CAN##n##_Error_Handler(void)
DECLARE_IRQS(0); DECLARE_IRQS(1); DECLARE_IRQS(2); DECLARE_IRQS(3);

static const can_bus_t *const buses[] = { &can0, &can1, &can2, &can3 };
static void (*const rx_irq[])(void) = {
    CAN0_ORed_0_15_MB_Handler, CAN1_ORed_0_15_MB_Handler,
    CAN2_ORed_0_15_MB_Handler, CAN3_ORed_0_15_MB_Handler
};
static void (*const error_irq[])(void) = {
    CAN0_Error_Handler, CAN1_Error_Handler, CAN2_Error_Handler, CAN3_Error_Handler
};
static FlexCanDrvType *const devices[] = {
    &cvm_mcu.flexCanDrv0, &cvm_mcu.flexCanDrv1, &cvm_mcu.flexCanDrv2, &cvm_mcu.flexCanDrv3
};
static unsigned port, enabled_mask, enable_calls, pending_clears;
static unsigned status_reads, error_clears, configure_calls, clock_calls;
static unsigned rx_calls, error_calls;
static bool clock_ok, bus_off, ack_error, pending_rx, owned;
static bool abort_fails, error_interrupt;

static void require(bool condition, const char *why)
{
    if (!condition) {
        fprintf(stderr, "CAN%u: %s\n", port, why);
        exit(1);
    }
}

bool ClockDrv_GetFreq(const int *clock, int source, uint32_t *hz)
{
    require(clock == &cvm_mcu.clockDrv && source == CLOCKDRV_APB, "wrong clock query");
    ++clock_calls;
    *hz = 48000000U;
    return clock_ok;
}
void NVIC_EnableIRQ(IRQn_Type irq) { enabled_mask |= 1U << irq; ++enable_calls; }
void NVIC_DisableIRQ(IRQn_Type irq) { enabled_mask &= ~(1U << irq); }
void NVIC_ClearPendingIRQ(IRQn_Type irq) { (void)irq; ++pending_clears; }
void NVIC_SetPriority(IRQn_Type irq, unsigned priority) { (void)irq; (void)priority; }

void FlexCanDrv_GetDefaultCfg(FlexCanDrv_ControllerCfgType *cfg) { memset(cfg, 0, sizeof(*cfg)); }
void FlexCanDrv_BitTimingCalc(FlexCanDrv_BitTimingType *timing, uint32_t hz, uint32_t baud,
                              uint16_t sample, uint16_t sjw, uint8_t fd)
{
    (void)timing; (void)hz; (void)baud; (void)sample; (void)sjw; (void)fd;
}
void FlexCanDrv_Configure(FlexCanDrvType *drv, const FlexCanDrv_ControllerCfgType *cfg)
{
    require(drv == devices[port] && cfg->msgNum != 0U, "wrong configured instance");
    ++configure_calls;
}
void FlexCanDrv_GetErrorStatusFlag(FlexCanDrvType *drv, FlexCanDrv_ErrStatusType *status)
{
    require(drv == devices[port], "wrong status source");
    memset(status, 0, sizeof(*status));
    status->ackErr = ack_error;
    status->errInt = error_interrupt;
    ack_error = false; /* Reading ESR1 clears ACKERR, not ERRINT. */
    if (bus_off)
        status->fltConfSts = FLEXCANDRV_FLTCONFSTS_BUSOFF;
    ++status_reads;
}
void FlexCanDrv_ClearErrStatusFlag(FlexCanDrvType *drv, uint32_t mask)
{
    require(drv == devices[port] && mask != 0U, "wrong clear operation");
    require(mask == FLEXCANDRV_ESR_STATUS_ERRINT_MASK, "unexpected W1C mask");
    error_interrupt = false;
    ++error_clears;
}
uint8_t FlexCanDrv_GetMsgObjFlag(FlexCanDrvType *drv, uint8_t mb)
{
    require(drv == devices[port], "wrong mailbox source");
    return mb == 0 && pending_rx;
}
void FlexCanDrv_ClearMsgObjFlag(FlexCanDrvType *drv, uint8_t mb)
{
    require(drv == devices[port] && mb == 0, "wrong receive mailbox");
    pending_rx = false;
}
void FlexCanDrv_GetRxMsg(FlexCanDrvType *drv, FlexCanDrv_MsgObjType *frame)
{
    require(drv == devices[port] && frame->msgBufId == 0, "wrong receive buffer");
    frame->msgId = 0x123;
    frame->dlc = 1;
    frame->data[0] = 0x42;
}

/* These paths are deliberately outside this test; an accidental call is an error. */
void FlexCanDrv_CfgMsgObj(FlexCanDrvType *d, const FlexCanDrv_MsgCfgType *c, uint8_t mb)
{ (void)d; (void)c; (void)mb; abort(); }
void FlexCanDrv_SetTxMsg(FlexCanDrvType *d, FlexCanDrv_MsgObjType *f)
{ (void)d; (void)f; abort(); }
uint8_t FlexCanDrv_AbortPendingTxMsg(FlexCanDrvType *d, FlexCanDrv_MsgObjType *f)
{
    volatile uint32_t *word;

    require(d == devices[port] && f->msgBufId >= 16U, "wrong abort mailbox");
    word = &host_regs[port].MSGBUF[4U * f->msgBufId];
    if (abort_fails)
        return 0xFFU;
    *word = (*word & ~(0xFU << 24)) | (0x9U << 24);
    return 1;
}
canif_channel_t *canif_find(const can_bus_t *bus)
{
    static canif_channel_t channel;
    if (owned && bus == buses[port])
        return &channel;
    return NULL;
}
canif_tx_result_t canif_send(unsigned ch, const can_msg_t *msg) { (void)ch; (void)msg; abort(); }
int xtoi(const char *s, int *v) { (void)s; (void)v; abort(); }
int cmd_is_repeated(void) { abort(); }
uint32_t time_now_ms(void) { abort(); }
int in_list_str(const char *key, const char *const names[], int count)
{
    for (int i = 0; i < count; ++i) {
        if (!strcmp(key, names[i]))
            return i;
    }
    return -1;
}

static void rx_notify(const can_bus_t *bus, can_msg_t *msg)
{
    require(bus == buses[port] && msg->id == 0x123 && msg->data[0] == 0x42, "wrong RX callback");
    ++rx_calls;
}
static void err_notify(const can_bus_t *bus, const can_status_t *status)
{
    require(bus == buses[port] && (status->events & CAN_ERR_ACK) != 0, "wrong ERR callback");
    ++error_calls;
}
static void check_status(bool ready)
{
    can_status_t status;
    int rc = buses[port]->status(&status);
    require((rc == 0) == ready, "unexpected status result");
}

static void run_case(const char *name)
{
    const can_cfg_t cfg = CAN_CFG_DEF;
    const can_bus_t *bus = buses[port];
    const unsigned all_irqs = 7U << (3U * port);
    char port_name[] = { (char)('0' + port), 0 };
    char *select_bus[] = { "can", "bus", port_name };
    char *init[] = { "can", "init" };
    if (!strncmp(name, "shell-", 6)) {
        cmd_can.func(3, select_bus);
        require(can_cmd == bus, "shell selected wrong bus");
        clock_ok = strcmp(name, "shell-fail") != 0;
        owned = !strcmp(name, "shell-owned");
        bus_off = !strcmp(name, "shell-busoff");
        cmd_can.func(2, init);
        if (owned) {
            require(clock_calls == 0 && configure_calls == 0, "reconfigured owned port");
        } else if (clock_ok) {
            require(status_reads == 1 && configure_calls == 1, "no status check after init");
        } else {
            require(clock_calls == 1 && configure_calls == 0, "clock failure setup invalid");
        }
        return;
    }
    if (!strcmp(name, "failed-reinit")) {
        clock_ok = true;
        bus->init(&cfg);
        require(bus->ioctl(CAN_IOCTL_ISR_RX0, rx_notify) == 0, "initial RX");
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_notify) == 0, "initial ERR");
        clock_ok = false;
        bus->init(&cfg);
        check_status(false);
        require(enabled_mask == 0, "old IRQ enabled");
        require(bus->ioctl(CAN_IOCTL_ISR_RX0, rx_notify) != 0, "reinit accepted RX");
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_notify) != 0, "reinit accepted ERR");
        require(bus->ioctl(CAN_IOCTL_CLEAR_ERR) != 0 && error_clears == 0, "reinit cleared errors");
        return;
    }
    if (!strcmp(name, "regs")) {
        char *regs[] = { "can", "regs" };

        host_regs[port].MCR = FLEXCAN_MCR_FRZ_MASK | FLEXCAN_MCR_HALT_MASK |
                              FLEXCAN_MCR_FRZACK_MASK;
        host_regs[port].CTRL1 = 0x00001555U;
        cmd_can.func(3, select_bus);
        cmd_can.func(2, regs);
        return;
    }
    if (!strcmp(name, "flush")) {
        volatile uint32_t *word;

        clock_ok = true;
        bus->init(&cfg);
        word = &host_regs[port].MSGBUF[4U * 16U];
        *word = 0xCU << 24; /* first TX slot has a pending request */
        require(bus->ioctl(CAN_IOCTL_FLUSH_TX0) == 0, "flush success");
        require(((*word >> 24) & 0xFU) == 0x8U, "aborted slot not recycled");
        require(bus->ioctl(CAN_IOCTL_FLUSH_TX0) == 0, "flush idle");

        *word = 0xEU << 24;
        abort_fails = true;
        require(bus->ioctl(CAN_IOCTL_FLUSH_TX0) != 0, "failed abort reported success");
        require(((*word >> 24) & 0xFU) == 0xEU, "failed abort changed the slot");
        abort_fails = false;
        return;
    }
    if (!strcmp(name, "ready")) {
        clock_ok = true;
        bus->init(&cfg);
        check_status(true);
        require(bus->ioctl(CAN_IOCTL_ISR_RX0, rx_notify) == 0, "RX registration");
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_notify) == 0, "ERR registration");
        require(enabled_mask == all_irqs, "IRQ set for wrong controller");
        pending_rx = true;
        rx_irq[port]();
        ack_error = true;
        error_interrupt = true;
        error_irq[port]();
        require(rx_calls == 1 && error_calls == 1, "callbacks not delivered");
        require(status_reads == 2, "error ISR sampled ESR1 more than once");
        require(bus->ioctl(CAN_IOCTL_CLEAR_ERR) == 0 && error_clears == 1, "empty snapshot must not issue W1C");
        require(status_reads == 3, "explicit clear must sample ESR1 once");
        can_status_t status;
        require(bus->status(&status) == 0 && status.events == 0, "clear did not reset latch");
        require(status_reads == 4, "status poll sampled ESR1 more than once");
    } else if (!strcmp(name, "cold-rx")) {
        require(bus->ioctl(CAN_IOCTL_ISR_RX0, rx_notify) != 0, "accepted cold RX");
    } else if (!strcmp(name, "cold-err")) {
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_notify) != 0, "accepted cold ERR");
    } else if (!strcmp(name, "cold-clear")) {
        require(bus->ioctl(CAN_IOCTL_CLEAR_ERR) != 0, "accepted cold clear");
    } else {
        require(!strcmp(name, "cold-remove"), "unknown case");
    }
    if (!clock_ok) {
        require(enable_calls == 0 && pending_clears == 0, "cold operation touched IRQ");
        require(status_reads == 0 && error_clears == 0, "cold operation touched FlexCAN");
    }
    for (int i = 0; i < 2; ++i) {
        require(bus->ioctl(CAN_IOCTL_ISR_RX0, (can_rx_handler_t)0) == 0, "RX removal");
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, (can_err_handler_t)0) == 0, "ERR removal");
        require(enabled_mask == 0, "IRQ enabled after removal");
    }
}
int main(int argc, char **argv)
{
    if (argc != 3 || atoi(argv[1]) < 0 || atoi(argv[1]) > 3)
        return 2;
    port = (unsigned)atoi(argv[1]);
    devices[port]->flexCanReg = &host_regs[port];
    devices[port]->initHwPar.canRamNum = 1;
    run_case(argv[2]);
    return 0;
}
