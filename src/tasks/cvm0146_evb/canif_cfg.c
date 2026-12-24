/**
 * @file    canif_cfg.c
 * @brief   Declare EVB CAN channels, route order and required-port mask.
 * @details The product owns static channel storage and RX fences. Diagnostic
 *          routes precede the DBC data routes on CAN0; the board uses the
 *          required mask to decide whether communication may start.
 * @par File type
 * Product communication configuration.
 * @author  binbina <qingbinjia@qq.com>
 */
#include "canif_cfg.h"
#include "comm.h"

#if CONFIG_DRIVER_CAN0 != 1
#error EVB CanIf needs CAN0
#endif
#if CONFIG_DBC == 1 && CONFIG_DRIVER_CAN1 != 1
#error EVB DBC needs CAN1
#endif
#if CONFIG_UDS == 1 && CONFIG_ISOTP != 1
#error UDS needs ISO-TP
#endif

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define STD_DATA (CAN_MSK_IDE | CAN_MSK_RTR | CAN_MSK_SID)

/* 每路只分配一份队列。channel 是物理编号，不是数组下标。 */
canif_channel_t comm_ports[] = {
	{
		.bus = &can0, .channel = 0,
#if CONFIG_UDS == 1
		.tx_failed = comm_diag_tx_failed,
#endif
	},
#if CONFIG_DRIVER_CAN1 == 1
	{.bus = &can1, .channel = 1},
#endif
};
const unsigned comm_port_count = COUNT(comm_ports);
volatile comm_faults_t comm_faults[COUNT(comm_ports)];

unsigned comm_required_can_mask(void)
{
	unsigned required = 0;
	for (unsigned i = 0; i < comm_port_count; ++i) {
		const unsigned channel = comm_ports[i].channel;
		if (channel >= 4U)
			return ~0U; /* Invalid EVB port: no set of four controllers satisfies it. */
		required |= 1U << channel;
	}
	return required;
}

void comm_observe_status(uint32_t now_ms)
{
	for (unsigned i = 0; i < comm_port_count; ++i) {
		const canif_channel_t *port = &comm_ports[i];
		sys_fault_sample(&comm_faults[i].status_error, port->status_error, now_ms);
		if (!port->status_error)
			sys_fault_sample(&comm_faults[i].bus_off, port->bus_off, now_ms);
	}
}

#if CONFIG_DBC == 1
static canif_rx_fence_t can0_dbc_fence;
static canif_rx_fence_t can1_dbc_fence;
#endif

#if CONFIG_UDS == 1 || CONFIG_DBC == 1
/* CAN0：先匹配诊断 ID，再把其余数据帧交给 DBC。 */
const canif_route_t comm_routes[] = {
#if CONFIG_UDS == 1
	{.channel = 0, .cid = DIAG_PHYS, .mask = STD_DATA, .receive = comm_diag_receive},
	{.channel = 0, .cid = DIAG_FUNC, .mask = STD_DATA, .receive = comm_diag_receive},
#endif
#if CONFIG_DBC == 1
	{.channel = 0, .mask = CAN_MSK_RTR, .receive = comm_dbc_receive,
	 .rx_fence = &can0_dbc_fence},
	{.channel = 1, .mask = CAN_MSK_RTR, .receive = comm_dbc_receive,
	 .rx_fence = &can1_dbc_fence},
#endif
};
const unsigned comm_route_count = COUNT(comm_routes);
#endif
