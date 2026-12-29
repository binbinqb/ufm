/**
 * @file    evb_filters.c
 * @brief   Check EVB product filters and routes with diagnostics enabled or disabled.
 * @details A fake controller compares the actual installed IDs to the product routes.
 * @par File type
 * Host integration test.
 */
#include <assert.h>
#include "canif_tables.h"

static int install(const can_filter_t *filters, int count)
{
    assert(filters == can0_filters);
    assert(count == 4 + 2 * CONFIG_UDS);
    for (int i = 0; i < count; ++i) {
        assert(filters[i].cid == canif_cfg_routes[i].cid);
        assert(filters[i].msk == canif_cfg_routes[i].mask);
    }
    return 0;
}

const can_bus_t can0 = {.filt = install};
const can_bus_t can1 = {0};

void comm_dbc_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms)
{
    (void)channel;
    (void)msg;
    (void)received_ms;
}

#if CONFIG_UDS == 1
void comm_diag_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms)
{
    (void)channel;
    (void)msg;
    (void)received_ms;
}

void comm_diag_tx_failed(const can_msg_t *msg)
{
    (void)msg;
}
#endif

int main(void)
{
    assert(can_cfg_install_filters(&can0) == 0);
    assert(can_cfg_install_filters(&can1) != 0);
    assert(CANIF_CFG_ROUTE_COUNT == 6U + 2U * CONFIG_UDS);
#if CONFIG_UDS == 1
    assert(canif_cfg_ports[0].tx_failed == comm_diag_tx_failed);
    assert(can0_filters[0].cid == 0x7DFU && can0_filters[1].cid == 0x7E0U);
    assert(canif_cfg_routes[0].receive == comm_diag_receive);
    assert(canif_cfg_routes[1].receive == comm_diag_receive);
#else
    assert(canif_cfg_ports[0].tx_failed == NULL);
#endif
    for (unsigned i = 2U * CONFIG_UDS; i < CANIF_CFG_ROUTE_COUNT; ++i) {
        const canif_route_t *route = &canif_cfg_routes[i];
        assert(route->receive == comm_dbc_receive);
        assert(route->rx_fence == &canif_cfg_fences[route->channel]);
        assert(route->cid != 0x7DFU && route->cid != 0x7E0U);
    }
    return 0;
}
