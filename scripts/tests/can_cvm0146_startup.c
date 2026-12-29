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
static bool nested_irq, malloc_fails;
static unsigned rx_flag_reads, rx_clears, rx_gets, filter_calls, abort_calls, alloc_calls;
static unsigned requested_baud, requested_sample, tx_slots, low_priorities;
static unsigned abort_result_code = 9U;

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
void NVIC_SetPriority(IRQn_Type irq, unsigned priority)
{
    if (priority == 3U)
        low_priorities |= 1U << irq;
}

void FlexCanDrv_GetDefaultCfg(FlexCanDrv_ControllerCfgType *cfg) { memset(cfg, 0, sizeof(*cfg)); }
void FlexCanDrv_BitTimingCalc(FlexCanDrv_BitTimingType *timing, uint32_t hz, uint32_t baud,
                              uint16_t sample, uint16_t sjw, uint8_t fd)
{
    (void)hz; (void)sjw; (void)fd;
    requested_baud = baud;
    requested_sample = sample;
    *timing = (FlexCanDrv_BitTimingType){
        .prescalerDiv = 6, .propSeg = 6, .phaseSeg1 = 5, .phaseSeg2 = 4, .resyncJumpWidth = 3
    };
}
void FlexCanDrv_Configure(FlexCanDrvType *drv, const FlexCanDrv_ControllerCfgType *cfg)
{
    require(drv == devices[port] && cfg->msgNum != 0U, "wrong configured instance");
    require(cfg->msgCfg[1].msgBufId == 16U, "TX boundary");
    tx_slots = cfg->msgCfg[1].msgBufLen;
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
    bool sampled = mb == 0 && pending_rx;
    ++rx_flag_reads;
    if (sampled && nested_irq) {
        nested_irq = false;
        rx_irq[port]();
    }
    return sampled;
}
void FlexCanDrv_ClearMsgObjFlag(FlexCanDrvType *drv, uint8_t mb)
{
    require(drv == devices[port] && mb < 16U, "wrong receive mailbox");
    ++rx_clears;
    if (mb == 0)
        pending_rx = false;
}
void FlexCanDrv_GetRxMsg(FlexCanDrvType *drv, FlexCanDrv_MsgObjType *frame)
{
    require(drv == devices[port] && frame->msgBufId == 0, "wrong receive buffer");
    ++rx_gets;
    frame->msgId = 0x123;
    frame->dlc = 1;
    frame->data[0] = 0x42;
}

/* These paths are deliberately outside this test; an accidental call is an error. */
void FlexCanDrv_CfgMsgObj(FlexCanDrvType *d, const FlexCanDrv_MsgCfgType *c, uint8_t mb)
{ require(d == devices[port] && c != NULL && mb < 16U, "wrong filter mailbox"); ++filter_calls; }
void FlexCanDrv_SetTxMsg(FlexCanDrvType *d, FlexCanDrv_MsgObjType *f)
{ (void)d; (void)f; abort(); }
uint8_t FlexCanDrv_AbortPendingTxMsg(FlexCanDrvType *d, FlexCanDrv_MsgObjType *f)
{
    volatile uint32_t *word;

    require(d == devices[port] && f->msgBufId >= 16U, "wrong abort mailbox");
    word = &host_regs[port].MSGBUF[4U * f->msgBufId];
    ++abort_calls;
    if (abort_fails)
        return 0xFFU;
    *word = (*word & ~(0xFU << 24)) | (abort_result_code << 24);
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
int cmd_is_repeated(void) { return 0; }
uint32_t time_now_ms(void) { return 0; }
void *host_malloc(size_t size)
{
    ++alloc_calls;
    if (malloc_fails)
        return NULL;
    return malloc(size);
}
void host_free(void *ptr) { free(ptr); }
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

static void check_ownership(const char *name)
{
    const can_cfg_t cfg = CAN_CFG_DEF;
    const can_bus_t *bus = buses[port];
    char port_name[] = {(char)('0' + port), 0};
    char *select_bus[] = {"can", "bus", port_name};
    char *irq_on[] = {"can", "irq", "on"};
    char *irq_off[] = {"can", "irq", "off"};
    char *recv[] = {"can", "recv"};
    char *filt[] = {"can", "filt"};
    can_msg_t msg = {.id = 0x123};

    if (!strcmp(name, "own-cold-flush")) {
        require(bus->ioctl(CAN_IOCTL_FLUSH_RX0) != 0, "cold RX0 flush succeeded");
        require(bus->ioctl(CAN_IOCTL_FLUSH_RX) != 0, "cold RX flush succeeded");
        require(!rx_clears, "cold touched RX");
        return;
    }
    if (!strncmp(name, "own-format", 10)) {
        char line[64];
        memset(line, 0x5A, sizeof(line));
        msg.dlc = 8U;
        for (unsigned i = 0; i < 8; ++i)
            msg.data[i] = (uint8_t)('A' + i);
        if (!strcmp(name, "own-format-invalid")) {
            msg.dlc = 9;
            can_msg_print(line, &msg);
            require(line[0] == '\0', "invalid DLC did not produce empty output");
        } else if (!strcmp(name, "own-format-console")) {
            malloc_fails = true;
            can_msg_print(NULL, &msg);
            require(!alloc_calls, "printing allocated memory");
        } else {
            can_msg_print(line, &msg);
            require(strstr(line, "41 42 43 44 45 46 47 48") != NULL, "eight data bytes not printed");
            require(strstr(line, "ABCDEFGH") != NULL, "ASCII display missing");
            msg.dlc = 0;
            can_msg_print(line, &msg);
            require(strstr(line, "0x00000123") != NULL, "zero DLC header missing");
            require(strstr(line, "41") == NULL, "zero DLC printed old payload");
        }
        return;
    }

    clock_ok = true;
    bus->init(&cfg);
    if (!strncmp(name, "own-tx-", 7)) {
        volatile uint32_t *word = &host_regs[port].MSGBUF[4U * 16U];
        if (!strcmp(name, "own-tx-idle")) {
            *word = 0;
            require(bus->ioctl(CAN_IOCTL_FLUSH_TX0) == 0, "inactive 0 rejected");
            *word = 8U << 24;
            require(bus->ioctl(CAN_IOCTL_FLUSH_TX0) == 0, "inactive 8 rejected");
            require(!abort_calls, "idle initiated abort");
        } else if (!strcmp(name, "own-tx-abort-idle")) {
            abort_result_code = 0;
            *word = 0xCU << 24;
            require(bus->ioctl(CAN_IOCTL_FLUSH_TX0) == 0 && *word == 0, "abort result 0 rejected");
            abort_result_code = 8;
            *word = 0xEU << 24;
            require(bus->ioctl(CAN_IOCTL_FLUSH_TX0) == 0 && *word == 8U << 24, "abort result 8 rejected");
            require(abort_calls == 2U, "abort requests missing");
        } else {
            unsigned code = (unsigned)atoi(name + 11);
            *word = code << 24;
            require(bus->ioctl(CAN_IOCTL_FLUSH_TX0) != 0, "unproven TX code accepted");
            require(*word == code << 24 && !abort_calls, "invalid mailbox changed");
        }
        return;
    }

    cmd_can.func(3, select_bus);
    cmd_can.func(3, irq_on);
    if (!strcmp(name, "own-shell-recv")) {
        pending_rx = true;
        nested_irq = true;
        cmd_can.func(2, recv);
        require(!rx_flag_reads && !rx_gets, "owned shell poll read mailbox");
        nested_irq = false;
        rx_irq[port]();
        require(rx_gets == 1U && !pending_rx, "owner ISR missed frame");
    } else if (!strcmp(name, "own-shell-filt")) {
        require(bus->disable_rx() != 0, "disabled RX under active owner");
        cmd_can.func(2, filt);
        require(!rx_clears && !filter_calls, "owned shell filter touched mailbox");
        cmd_can.func(3, irq_off);
        cmd_can.func(2, filt);
        require(rx_clears == 16U && filter_calls == 1U, "unowned filter failed");
        require(bus->disable_rx() == 0, "TX only rejected");
        require(rx_clears == 32U && filter_calls == 1U, "RX mailbox rearmed");
        require(bus->filt(NULL, 0) == 0 && filter_calls == 2U, "legacy accept-all changed");
    } else if (!strcmp(name, "own-rx-flush")) {
        require(bus->ioctl(CAN_IOCTL_FLUSH_RX0) != 0, "owned RX0 flush accepted");
        require(bus->ioctl(CAN_IOCTL_FLUSH_RX) != 0, "owned RX flush accepted");
        require(!rx_clears, "owned flush touched mailbox");
        cmd_can.func(3, irq_off);
        require(bus->ioctl(CAN_IOCTL_FLUSH_RX0) == 0, "unowned RX0 flush rejected");
        require(bus->ioctl(CAN_IOCTL_FLUSH_RX) == 0, "unowned RX flush rejected");
        require(rx_clears == 32U, "unowned RX flush missing clear");
    } else if (!strcmp(name, "own-rx-poll")) {
        require(bus->recv(&msg) != 0, "owned direct poll accepted");
        require(bus->ioctl(CAN_IOCTL_RX0, &msg) != 0, "owned ioctl poll accepted");
        require(!rx_flag_reads, "owned direct poll sampled mailbox");
        cmd_can.func(3, irq_off);
        pending_rx = true;
        require(bus->recv(&msg) == 0 && msg.data[0] == 0x42, "unowned poll failed");
    } else {
        require(false, "unknown ownership scenario");
    }
}

static void run_case(const char *name)
{
    const can_cfg_t cfg = CAN_CFG_DEF;
    const can_bus_t *bus = buses[port];
    const unsigned all_irqs = 7U << (3U * port);
    char port_name[] = { (char)('0' + port), 0 };
    char *select_bus[] = { "can", "bus", port_name };
    char *init[] = { "can", "init" };
    if (!strcmp(name, "controller")) {
        can_cfg_t custom = {.baud = 250000U, .sample_point = 8000U,
                            .tx_mailboxes = 8U, .irq_priority = 3U};
        clock_ok = true;
        require(bus->init(&custom) == CAN_INIT_OK, "custom startup");
        require(requested_baud == 250000U && requested_sample == 8000U, "bit timing");
        require(tx_slots == 8U && low_priorities == all_irqs, "TX slots and priorities");
        custom.tx_mailboxes = 17U;
        require(bus->init(&custom) == CAN_INIT_INVALID, "oversized TX partition");
        custom.tx_mailboxes = 8U;
        custom.irq_priority = 1U;
        require(bus->init(&custom) == CAN_INIT_INVALID, "reserved priority");
        custom.irq_priority = 2U;
        custom.sample_point = 9999U;
        require(bus->init(&custom) == CAN_INIT_INVALID, "invalid sample point");
        require(configure_calls == 1U, "invalid configuration reached hardware");
        return;
    }
    if (!strcmp(name, "rx-overrun")) {
        can_status_t status;
        can_msg_t msg;
        volatile uint32_t *cs = &host_regs[port].MSGBUF[0];
        clock_ok = true;
        require(bus->init(&cfg) == CAN_INIT_OK, "startup failed");
        pending_rx = true;
        *cs = 7U << 24;
        require(bus->recv(&msg) != 0 && pending_rx, "busy mailbox consumed");
        *cs = 2U << 24;
        require(bus->recv(&msg) == 0, "full mailbox missed");
        require(bus->status(&status) == 0 && status.events == 0, "false overrun");

        *cs = 6U << 24;
        pending_rx = true;
        ack_error = true;
        require(bus->recv(&msg) == 0 && msg.data[0] == 0x42, "latest frame missing");
        require(bus->status(&status) == 0, "status unavailable");
        require(status.events == (CAN_ERR_RX_OVERRUN | CAN_ERR_ACK), "lost event");
        require(bus->ioctl(CAN_IOCTL_CLEAR_ERR) == 0, "clear failed");
        require(bus->status(&status) == 0 && status.events == 0, "sticky after clear");

        require(bus->ioctl(CAN_IOCTL_ISR_RX0, rx_notify) == 0, "RX registration");
        pending_rx = true;
        rx_irq[port]();
        require(rx_calls == 1 && !pending_rx, "ISR delivery");
        require(bus->status(&status) == 0 && status.events == CAN_ERR_RX_OVERRUN,
                "wrong ISR event");
        require(bus->status(&status) == 0 && status.events == CAN_ERR_RX_OVERRUN,
                "poll consumed latch");
        require(bus->init(&cfg) == CAN_INIT_OK, "restart failed");
        require(bus->status(&status) == 0 && status.events == 0, "stale overrun");
        return;
    }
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
        require(bus->init(&cfg) == CAN_INIT_OK, "startup failed");
        require(bus->ioctl(CAN_IOCTL_ISR_RX0, rx_notify) == 0, "initial RX");
        require(bus->ioctl(CAN_IOCTL_ISR_ERR, err_notify) == 0, "initial ERR");
        clock_ok = false;
        require(bus->init(&cfg) == CAN_INIT_CLOCK, "wrong clock failure");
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
        require(bus->init(&cfg) == CAN_INIT_OK, "startup failed");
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
        require(bus->init(&cfg) == CAN_INIT_OK, "startup failed");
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
    if (!strncmp(argv[2], "own-", 4))
        check_ownership(argv[2]);
    else
        run_case(argv[2]);
    return 0;
}
