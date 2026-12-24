/**
 * @file turn_lamp_comm_init.c
 * @brief Test the real TurnLamp initialization and CAN queue on Host.
 * @author binbina <qingbinjia@qq.com>
 * @date 2026-12-24
 */
#include "comm.h"
#include "canif.h"
#include "dbc_binding_can0.h"
#include "dbc_bindings.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static can_rx_handler_t receive;
static unsigned installs, sends;
static uint32_t ticks;
static bool install_fails;

uint32_t time_now_ms(void)
{
    return ticks;
}

static int ioctl(int command, ...)
{
    assert(command == CAN_IOCTL_ISR_RX0);
    va_list args;
    va_start(args, command);
    can_rx_handler_t handler = va_arg(args, can_rx_handler_t);
    va_end(args);
    ++installs;
    if (install_fails)
        return -1;
    receive = handler;
    return 0;
}

static int status(can_status_t *out)
{
    *out = (can_status_t){.state = CAN_NODE_ERROR_ACTIVE, .bus_off_generation = 0U};
    return 0;
}

static int send(const can_msg_t *msg)
{
    assert(msg->dlc == 8U && !msg->ide && !msg->rtr);
    ++sends;
    return CAN_SEND_OK;
}

const can_bus_t can0 = {.ioctl = ioctl, .send = send, .status = status};

static bool verify_unbound(unsigned expected_installs)
{
    canif_channel_t *port = canif_find(&can0);
    unsigned received = 0, drops = 0;
    if (receive != NULL && port != NULL) {
        can_msg_t msg = {.id = 0x123U, .dlc = 8U};
        for (unsigned i = 0; i < 6U; ++i)
            receive(&can0, &msg);
        received = port->received;
        drops = port->rx_drop;
    }
    printf("failure: installs=%u bound=%u callback=%u received=%u drop=%u enabled=%u\n",
           installs, port != NULL, receive != NULL, received, drops,
           dbc_bind_tx_enabled(DBCCOMM_NODE_0));
    return installs == expected_installs && port == NULL && receive == NULL &&
           !dbc_bind_tx_enabled(DBCCOMM_NODE_0);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (!strcmp(argv[1], "bad-config")) {
        const DbcComm_TxMsgInfoType *config = dbc_can0.tx.config;
        assert(config != NULL);
        dbc_can0.tx.config = NULL;
        assert(!comm_init());
        if (!verify_unbound(0U))
            return 1;
        dbc_can0.tx.config = config;
    } else if (!strcmp(argv[1], "irq-failure")) {
        install_fails = true;
        assert(!comm_init());
        if (!verify_unbound(1U))
            return 1;
        install_fails = false;
    } else {
        assert(!strcmp(argv[1], "normal"));
    }

    assert(comm_init());
    assert(receive != NULL && canif_find(&can0) != NULL);
    assert(dbc_bind_tx_enabled(DBCCOMM_NODE_0));
    unsigned expected_installs = 1U;
    if (!strcmp(argv[1], "irq-failure"))
        expected_installs = 2U;
    assert(installs == expected_installs);
    for (ticks = 1U; ticks <= 200U; ++ticks) {
        comm_rx_run(1U);
        comm_tx_run(1U);
    }
    assert(sends > 0U && canif_tx_pending(canif_find(&can0)) == 0U);
    printf("healthy: installs=%u sent=%u\n", installs, sends);
    return 0;
}
