/**
 * @file    evb_non_rte.c
 * @brief   Link the EVB without product RTE tables and check the legacy routing order.
 * @details Bench traffic must not consume CAN0 diagnostic requests.
 * @par File type
 * Host integration test.
 */
#include <assert.h>
#include "canif_cfg.h"
#include "comm.h"

const can_bus_t can0 = {0};
const can_bus_t can1 = {0};

#if CONFIG_DBC == 1
void comm_dbc_receive(unsigned channel, const can_msg_t *msg, uint32_t tick)
{
    (void)channel;
    (void)msg;
    (void)tick;
}
#endif

#if CONFIG_UDS == 1
void comm_diag_receive(unsigned channel, const can_msg_t *msg, uint32_t tick)
{
    (void)channel;
    (void)msg;
    (void)tick;
}

void comm_diag_tx_failed(const can_msg_t *msg)
{
    (void)msg;
}
#endif

int main(void)
{
    assert(comm_port_count == 2U && comm_required_can_mask() == 3U);
    assert(comm_ports[0].bus == &can0 && comm_ports[1].bus == &can1);
#if CONFIG_DBC == 1 || CONFIG_UDS == 1
    unsigned i = 0;
#if CONFIG_UDS == 1
    assert(comm_ports[0].tx_failed == comm_diag_tx_failed);
    assert(comm_routes[0].cid == DIAG_PHYS && comm_routes[1].cid == DIAG_FUNC);
    for (; i < 2U; ++i) {
        assert(comm_routes[i].channel == 0U);
        assert(comm_routes[i].receive == comm_diag_receive);
        assert(comm_routes[i].mask == (CAN_MSK_IDE | CAN_MSK_RTR | CAN_MSK_SID));
    }
#endif
#if CONFIG_DBC == 1
    for (unsigned ch = 0; ch < 2U; ++ch, ++i) {
        assert(comm_routes[i].channel == ch);
        assert(comm_routes[i].receive == comm_dbc_receive);
        assert(comm_routes[i].mask == CAN_MSK_RTR && comm_routes[i].cid == 0U);
        assert(comm_routes[i].rx_fence != NULL);
    }
    assert(comm_routes[i - 1U].rx_fence != comm_routes[i - 2U].rx_fence);
#endif
    assert(comm_route_count == i);
#endif
    return 0;
}
