#include "comm.h"
#include "canif_cfg.h"
#include <string.h>
#if CONFIG_DBC == 1
#include "dbc_bindings.h"
#endif
#if CONFIG_UDS == 1
#include "uds_elapsed.h"
#include "uds_service10.h"
#include "uds_service22.h"
#include "uds_service3E.h"
#include "version.h"
#endif

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

#if CONFIG_DBC == 1
static uint32_t rx_now_ms;

static DbcComm_TxResult dbc_send(DbcComm_CanNodeType node, const DbcComm_CanMsgType *msg,
                             bool latest_only)
{
	canif_tx_result_t result;
	if (latest_only)
		result = canif_send_latest(node, msg);
	else
		result = canif_send(node, msg);
	switch (result) {
	case CANIF_TX_ACCEPTED: return DBC_TX_ACCEPTED;
	case CANIF_TX_BUSY:     return DBC_TX_BUSY;
	case CANIF_TX_OFFLINE:  return DBC_TX_OFFLINE;
	default:               return DBC_TX_INVALID;
	}
}

void comm_dbc_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms)
{
	if (!dbc_bind_rx_enabled((DbcComm_CanNodeType)channel))
		return;
	uint32_t age_ms = rx_now_ms - received_ms;
	/* 本轮取时间后中断又送来一帧，时间差会回绕，这条新帧按 0 ms 处理。 */
	if (age_ms > INT32_MAX)
		age_ms = 0;
	dbc_bind_receive_timed((DbcComm_CanNodeType)channel, msg, age_ms, received_ms);
}
#endif

#if CONFIG_UDS == 1
static uint8_t version[] = CONFIG_VERSION;
static Uds_DidType did[] = {
	{0xf189, UDS_VAR_TYPE_MAY_READ, UDS_SESSION_DEFAULT, UDS_SA_NONE, version, sizeof(version)-1}
};
static const Uds_ServiceType services[] = {
	{0x10, 2, true, UdsService10_SessionControl},
	{0x22, 3, false, UdsService22_ReadDataByIdentifier},
	{0x3e, 2, true, UdsService3E_TesterPresent}
};
static UdsType uds;
static uint8_t send_buf[UDS_RSP_LEN_MAX], recv_buf[UDS_MAX_PAYLOAD_SIZE];
#if CONFIG_LIB_SHELL == 1 && CONFIG_CANIF_CMD == 1
static unsigned diag_rx;

void comm_diag_debug_read(unsigned *received, uint8_t *session)
{
	*received = diag_rx;
	*session = uds.session;
}
#endif

static bool diag_offline(void)
{
	const canif_channel_t *port = canif_find(&can0);
	return !port || port->bus_off || port->status_error;
}

static int64_t diag_time(void)
{
	return uds.timeStamp_ms;
}

void comm_diag_tx_failed(const can_msg_t *msg)
{
	if (!msg->ide && !msg->rtr && msg->id == DIAG_RESP)
		IsoTp_Abort(&uds.isotp);
}

static int8_t diag_send(uint32_t id, const uint8_t *data, uint8_t len)
{
	if (len > 8 || id != DIAG_RESP)
		return ISOTP_RET_ERROR;
	can_msg_t msg = {.id = id, .dlc = len};
	memcpy(msg.data, data, len);
	if (canif_send(0, &msg) != CANIF_TX_ACCEPTED)
		return ISOTP_RET_ERROR;
	return ISOTP_RET_OK;
}

/** @brief Prepare the diagnostic server before CanIf installs RX callbacks. */
static int8_t diag_init(void)
{
	const Uds_ParamsType server = {
		.isotpParams = {
			.framePadding = true, .blockSize = 8,
			.recvPhysId = DIAG_PHYS, .recvFuncId = DIAG_FUNC, .sendid = DIAG_RESP,
			.sendBuf = send_buf, .sendBufSize = sizeof(send_buf),
			.recvBuf = recv_buf, .recvBufSize = sizeof(recv_buf),
			.sendCanMsg = diag_send, .getTimeMs = diag_time,
		},
		.p2Server_ms = 50, .p2xServer_10ms = 500, .s3Server_ms = 5000,
	};
	uds.seviceTable = services;
	uds.serviceNum = COUNT(services);
	uds.didTable = did;
	uds.didNum = COUNT(did);
	return Uds_Init(&uds, &server);
}

void comm_diag_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms)
{
	(void)channel;
	(void)received_ms;
	if (diag_offline())
		return;
	/* 功能寻址只接收单帧请求。 */
	if (msg->dlc < 2 || (msg->id == DIAG_FUNC && (msg->data[0] >> 4)))
		return;
#if CONFIG_LIB_SHELL == 1 && CONFIG_CANIF_CMD == 1
	++diag_rx;
#endif
	IsoTp_HandleIncomingCanMsg(&uds.isotp, msg->id, msg->data, msg->dlc);
	/* 先处理本次完整请求，再分发队列里的下一帧。 */
	Uds_Run(&uds);
}
#endif

#if CONFIG_DBC == 1
/* 每条 DBC 路由同时指定物理通道和接收边界，不能用通道号当数组下标。 */
bool comm_set_dbc_rx(const canif_route_t *route, bool enable)
{
	DbcComm_CanNodeType node = (DbcComm_CanNodeType)route->channel;
	if (enable == dbc_bind_rx_enabled(node))
		return true;

	/* 先记下第一条新帧的位置，再打开接收，不能让旧请求重新生效。 */
	if (enable && !canif_rx_fence_arm(route->channel, route->rx_fence))
		return false;

	dbc_bind_enable_rx(node, enable);
	return true;
}
#endif

/*
 * 先准备协议，再安装中断，最后允许 DBC 收发。
 * 绑定失败时不注册中断。注册失败由 CanIf 撤销已装好的回调。
 */
int comm_init(void)
{
#if CONFIG_DBC == 1
	DbcComm_CanNodeType failed_node;
	if (!dbc_bind_init(dbc_send, &failed_node)) {
		sys_error("CAN%u DBC initialization failed\n", (unsigned)failed_node);
		return -1;
	}
#endif
#if CONFIG_UDS == 1
	if (diag_init() != ISOTP_RET_OK) {
		sys_error("CAN0 diagnostic initialization failed\n");
		return -1;
	}
#endif

#if CONFIG_DBC == 1 || CONFIG_UDS == 1
	int result = canif_init(comm_ports, comm_port_count, comm_routes, comm_route_count);
#else
	int result = canif_init(comm_ports, comm_port_count, NULL, 0);
#endif
	if (result != 0)
		return result;

#if CONFIG_DBC == 1
	for (unsigned i = 0; i < comm_route_count; ++i) {
		const canif_route_t *route = &comm_routes[i];
		if (route->receive != comm_dbc_receive)
			continue;
		if (!comm_set_dbc_rx(route, true))
			return -1;
		dbc_bind_enable_tx((DbcComm_CanNodeType)route->channel, true);
	}
#endif
	return 0;
}

/* 即使本轮还没过 1 ms，也要分发新到的帧，不能只在计时推进时收发。 */
void comm_rx_run(uint32_t now_ms, uint32_t elapsed_ms)
{
#if CONFIG_DBC == 1
	rx_now_ms = now_ms;
#else
	(void)now_ms;
#endif
	if (elapsed_ms > 0) {
		canif_status_run();
#if CONFIG_UDS == 1
		if (diag_offline())
			IsoTp_Abort(&uds.isotp);
		uds_advance_ms(&uds, elapsed_ms);
#endif
#if CONFIG_DBC == 1
		dbc_bind_rx_elapsed(elapsed_ms);
#endif
	}
#if CONFIG_UDS == 1
	Uds_Run(&uds);
#endif
	canif_rx_run();
}

void comm_tx_run(uint32_t elapsed_ms)
{
#if CONFIG_DBC == 1
	if (elapsed_ms)
		dbc_bind_tx_elapsed(elapsed_ms);
#else
	(void)elapsed_ms;
#endif
	canif_tx_run();
}
