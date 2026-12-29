/**
 * @file    hardware_routes.c
 * @brief   Exercise exported EVB routes through the real foreground CanIf.
 * @details Only the controller interface, time and protocol consumers are simulated.
 * @par File type
 * Host integration test.
 */
#include <assert.h>
#include <stdarg.h>
#include "canif_cfg.h"

static can_rx_handler_t receive;
static unsigned diagnostics;
static unsigned business[2];

uint32_t time_now_ms(void)
{
    return 42U;
}

static int install(int command, ...)
{
    va_list args;
    assert(command == CAN_IOCTL_ISR_RX0);
    va_start(args, command);
    receive = va_arg(args, can_rx_handler_t);
    va_end(args);
    return 0;
}

static int read_status(can_status_t *status)
{
    *status = (can_status_t){.state = CAN_NODE_ERROR_ACTIVE};
    return 0;
}

static int send_frame(const can_msg_t *msg)
{
    (void)msg;
    return CAN_SEND_OK;
}

const can_bus_t can0 = {.ioctl = install, .send = send_frame, .status = read_status};
const can_bus_t can1 = {.ioctl = install, .send = send_frame, .status = read_status};

void comm_diag_tx_failed(const can_msg_t *msg)
{
    (void)msg;
    assert(false);
}

void comm_diag_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms)
{
    assert(channel == 0 && received_ms == 42U);
    assert(msg->id == 0x7DF || msg->id == 0x7E0);
    ++diagnostics;
}

void comm_dbc_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms)
{
    assert(channel < 2 && received_ms == 42U);
    assert(!msg->rtr);
    ++business[channel];
}

static void inject(const can_bus_t *bus, unsigned id, bool extended, bool remote)
{
    can_msg_t frame = {.id = id, .ide = extended, .rtr = remote, .dlc = 8};
    receive(bus, &frame);
    canif_rx_run();
}

int main(void)
{
    assert(CAN0_FILTER_COUNT == 5 && CAN0_RX_ID_COUNT == 6);
    assert(CAN0_TX_STD_7E8 == 0x7E8);
    assert(can0_filters[2].cid == 0x100);
    assert(can0_filters[2].msk == (CAN_MSK_IDE | CAN_MSK_RTR | 0x7EF));
    assert(can0_filters[3].cid == (CAN_CID_IDE | 0x1A000010U));
    assert(canif_init(canif_cfg_ports, CANIF_CFG_PORT_COUNT,
                      canif_cfg_routes, CANIF_CFG_ROUTE_COUNT) == 0);
    assert(receive != NULL);
    assert(canif_cfg_ports[0].tx_failed == comm_diag_tx_failed);
    assert(canif_cfg_routes[2].rx_fence != NULL);
    assert(canif_cfg_routes[2].rx_fence == canif_cfg_routes[3].rx_fence);
    assert(canif_cfg_routes[2].rx_fence != canif_cfg_routes[6].rx_fence);
    assert(canif_rx_fence_arm(0, canif_cfg_routes[2].rx_fence));
    inject(&can0, 0x7DF, false, false);
    assert(!canif_cfg_routes[2].rx_fence->armed);
    inject(&can0, 0x7E0, false, false);
    inject(&can0, 0x100, false, false);
    inject(&can0, 0x110, false, false);
    inject(&can0, 0x1A000010, true, false);
    inject(&can1, 0x240, false, false);
    assert(diagnostics == 2 && business[0] == 3 && business[1] == 1);
    inject(&can0, 0x100, true, false);
    inject(&can0, 0x100, false, true);
    inject(&can0, 0x101, false, false);
    inject(&can1, 0x100, false, false);
    inject(&can0, 0x7E0, true, false);
    assert(diagnostics == 2 && business[0] == 3 && business[1] == 1);
    return 0;
}
