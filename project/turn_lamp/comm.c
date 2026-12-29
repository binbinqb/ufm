#include "comm.h"
#include "canif_cfg.h"
#include "dbc_bindings.h"

static DbcComm_TxResult send_frame(DbcComm_CanNodeType node, const can_frame_t *msg, bool latest)
{
	canif_tx_result_t result;
	if (latest)
		result = canif_send_latest(node, msg);
	else
		result = canif_send(node, msg);
	switch (result) {
	case CANIF_TX_ACCEPTED: return DBC_TX_ACCEPTED;
	case CANIF_TX_BUSY: return DBC_TX_BUSY;
	case CANIF_TX_OFFLINE: return DBC_TX_OFFLINE;
	default: return DBC_TX_INVALID;
	}
}

bool comm_init(void)
{
	/* Validate bindings before publishing the irreversible CanIf registration. */
	if (!dbc_bind_init(send_frame, NULL))
		return false;

	/* 本产品只有周期上报，没有任何接收路由。 */
	if (canif_init(canif_cfg_ports, CANIF_CFG_PORT_COUNT,
		       canif_cfg_routes, CANIF_CFG_ROUTE_COUNT) != 0)
		return false;
	dbc_bind_enable_tx(DBCCOMM_NODE_0, true);
	return true;
}

void comm_rx_run(uint32_t elapsed)
{
	if (elapsed > 0)
		canif_status_run();
	canif_rx_run();
}

void comm_tx_run(uint32_t elapsed)
{
	if (elapsed > 0)
		dbc_bind_tx_elapsed(elapsed);
	canif_tx_run();
}
