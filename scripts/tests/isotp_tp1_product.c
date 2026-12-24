/**
 * @file    isotp_tp1_product.c
 * @brief   Verify EVB diagnostic init failure before CanIf subscribes to RX.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-24
 */
#include <assert.h>
#include <stdarg.h>
#include <string.h>
#include "comm.h"
#include "canif_cfg.h"

uint16_t test_diag_send_capacity;
static unsigned installs;
static unsigned responses;
static can_rx_handler_t rx[2];

uint32_t time_now_ms(void)
{
    return 0U;
}

static int ioctl(unsigned port, int cmd, va_list args)
{
    if (cmd != CAN_IOCTL_ISR_RX0)
        return -1;
    rx[port] = va_arg(args, can_rx_handler_t);
    if (rx[port])
        ++installs;
    return 0;
}

static int ioctl0(int cmd, ...)
{
    va_list args;
    va_start(args, cmd);
    int result = ioctl(0U, cmd, args);
    va_end(args);
    return result;
}

static int ioctl1(int cmd, ...)
{
    va_list args;
    va_start(args, cmd);
    int result = ioctl(1U, cmd, args);
    va_end(args);
    return result;
}

static int status(can_status_t *out)
{
    memset(out, 0, sizeof(*out));
    out->state = CAN_NODE_ERROR_ACTIVE;
    return 0;
}

static int send0(const can_msg_t *msg)
{
    if (msg->id == DIAG_RESP) {
        assert(msg->dlc == 8U && msg->data[1] == 0x50U);
        ++responses;
    }
    return CAN_SEND_OK;
}

static int send1(const can_msg_t *msg)
{
    (void)msg;
    return CAN_SEND_OK;
}

const can_bus_t can0 = {.ioctl = ioctl0, .status = status, .send = send0};
const can_bus_t can1 = {.ioctl = ioctl1, .status = status, .send = send1};

int main(void)
{
    test_diag_send_capacity = 0U;
    assert(comm_init() != 0);
    assert(installs == 0U && rx[0] == NULL && rx[1] == NULL);
    assert(canif_find(&can0) == NULL && canif_find(&can1) == NULL);

    test_diag_send_capacity = 512U;
    assert(comm_init() == 0);
    assert(installs == 2U && rx[0] && rx[1]);
    can_msg_t request = {.id = DIAG_PHYS, .dlc = 8U, .data = {2U, 0x10U, 3U}};
    rx[0](&can0, &request);
    comm_rx_run(0U, 0U);
    comm_tx_run(0U);
    assert(responses == 1U);
    return 0;
}
