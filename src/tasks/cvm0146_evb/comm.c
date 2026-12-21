#include "comm.h"
#include "canif_cfg.h"
#include <string.h>
#if CONFIG_DBC == 1
#include "dbc_bindings.h"
#endif
#if CONFIG_UDS == 1
#include "uds_service10.h"
#include "uds_service22.h"
#include "uds_service3E.h"
#include "version.h"
#endif
#if CONFIG_CANIF_CMD == 1 && CONFIG_LIB_SHELL == 1
#include "shell/cmd.h"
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

static void diag_init(void)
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
	Uds_Init(&uds, &server);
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
static bool set_dbc_rx(const canif_route_t *route, bool enable)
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
	diag_init();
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
		if (!set_dbc_rx(route, true))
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
		for (uint32_t tick = 0; tick < elapsed_ms; ++tick)
			Uds_Tick(&uds);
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

/* 调试入口暂时和运行代码放在一起，后续单独整理命令开关。 */
#if CONFIG_DBC == 1 && CONFIG_DBC_BENCH == 1 && CONFIG_EVB_RTE != 1 && CONFIG_CANIF_CMD == 1 && CONFIG_LIB_SHELL == 1
static bool send_reply_can0(void)
{
	const struct dbc_generated_can0_bench_request_t *v = &can0_bench_request;
	struct dbc_generated_can0_bench_reply_t reply = {
		.voltage = dbc_generated_can0_bench_reply_voltage_encode(
			dbc_generated_can0_bench_request_voltage_decode(v->voltage)),
		.temperature = dbc_generated_can0_bench_reply_temperature_encode(
			dbc_generated_can0_bench_request_temperature_decode(v->temperature)),
		.tag = v->tag, .enabled = v->enabled, .counter = v->counter, .bus = 0,
	};
	can0_bench_reply = reply;
	return can0_bench_reply_send();
}

static bool send_reply_can1(void)
{
	const struct dbc_generated_can1_bench_request_t *v = &can1_bench_request;
	struct dbc_generated_can1_bench_reply_t reply = {
		.voltage = dbc_generated_can1_bench_reply_voltage_encode(
			dbc_generated_can1_bench_request_voltage_decode(v->voltage)),
		.temperature = dbc_generated_can1_bench_reply_temperature_encode(
			dbc_generated_can1_bench_request_temperature_decode(v->temperature)),
		.tag = v->tag, .enabled = v->enabled, .counter = v->counter, .bus = 1,
	};
	can1_bench_reply = reply;
	return can1_bench_reply_send();
}

static bool send_reply(unsigned channel)
{
	if (channel == 0)
		return send_reply_can0();
	if (channel == 1)
		return send_reply_can1();
	return false;
}

static uint32_t bench_valid_count(unsigned channel)
{
	if (channel == 0)
		return can0_bench_request_valid_count;
	if (channel == 1)
		return can1_bench_request_valid_count;
	return 0;
}

static void bench_print(unsigned channel)
{
	if (channel == 0) {
		printf(" dbc=%u timeout=%u invalid=%u V=%.3f T=%.2f count=%u en=%u tag=%04X",
			can0_bench_request_valid_count, can0_bench_request_timeout(),
			can0_bench_request_invalid_count,
			dbc_generated_can0_bench_request_voltage_decode(can0_bench_request.voltage),
			dbc_generated_can0_bench_request_temperature_decode(can0_bench_request.temperature),
			can0_bench_request.counter, can0_bench_request.enabled, can0_bench_request.tag);
		return;
	}
	printf(" dbc=%u timeout=%u invalid=%u V=%.3f T=%.2f count=%u en=%u tag=%04X",
		can1_bench_request_valid_count, can1_bench_request_timeout(),
		can1_bench_request_invalid_count,
		dbc_generated_can1_bench_request_voltage_decode(can1_bench_request.voltage),
		dbc_generated_can1_bench_request_temperature_decode(can1_bench_request.temperature),
		can1_bench_request.counter, can1_bench_request.enabled, can1_bench_request.tag);
}
#endif

#if CONFIG_CANIF_CMD == 1 && CONFIG_LIB_SHELL == 1
static int cmd_canif(int argc, char **argv)
{
#if CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
	if (argc == 3 && !strcmp(argv[1], "tx") &&
	    (!strcmp(argv[2], "0") || !strcmp(argv[2], "1"))) {
		for (unsigned i = 0; i < comm_route_count; ++i) {
			const canif_route_t *route = &comm_routes[i];
			if (route->receive == comm_dbc_receive)
				dbc_bind_enable_tx((DbcComm_CanNodeType)route->channel, argv[2][0] == '1');
		}
	}
	if (argc == 4 && !strcmp(argv[1], "rx") &&
	    (!strcmp(argv[2], "0") || !strcmp(argv[2], "1")) &&
	    (!strcmp(argv[3], "0") || !strcmp(argv[3], "1"))) {
		const unsigned channel = (unsigned)(argv[2][0] - '0');
		const bool enable = argv[3][0] == '1';
		bool found = false;
		for (unsigned i = 0; i < comm_route_count; ++i) {
			const canif_route_t *route = &comm_routes[i];
			if (route->channel == channel && route->receive == comm_dbc_receive) {
				found = set_dbc_rx(route, enable);
				break;
			}
		}
		if (!found)
			cmd_return_e_exec("DBC RX unavailable");
		printf("CAN%u DBC RX=%u\n", channel, (unsigned)enable);
	}
	printf("RTE flush_errors=%u\n", dbc_can0.tx.packErrors + dbc_can1.tx.packErrors);
#endif
#if CONFIG_DBC == 1 && CONFIG_DBC_BENCH == 1 && CONFIG_EVB_RTE != 1
	if (argc == 3 && !strcmp(argv[1], "send") &&
	    (!strcmp(argv[2], "0") || !strcmp(argv[2], "1"))) {
		unsigned channel = argv[2][0] - '0';
		if (!bench_valid_count(channel))
			cmd_return_e_cnds("no DBC test frame");
		const can_bus_t *bus = &can0;
		if (channel == 1)
			bus = &can1;
		const canif_channel_t *port = canif_find(bus);
		if (!port)
			cmd_return_e_exec("TX unavailable");
		unsigned drops = port->tx_drop;
		if (!send_reply(channel) || drops != port->tx_drop)
			cmd_return_e_exec("TX unavailable");
		cmd_return("CAN%u queued", channel);
	}
#endif
	for (unsigned i = 0; i < comm_port_count; ++i) {
		canif_channel_t *port = &comm_ports[i];
		printf("CAN%u rx=%u tx=%u pending=%u drop=%u/%u off=%u status_error=%u tx_errors=%u", port->channel,
			port->received, port->submitted, port->pending, port->rx_drop, port->tx_drop, (unsigned)port->bus_off, (unsigned)port->status_error, port->tx_errors);
#if CONFIG_DBC == 1 && CONFIG_DBC_BENCH == 1 && CONFIG_EVB_RTE != 1
		bench_print(port->channel);
#endif
		printf("\n");
	}
#if CONFIG_UDS == 1
	printf("CAN0 isotp_rx=%u session=%02X\n", diag_rx, uds.session);
#endif
	return 0;
}
DECLARE_CMD(entry_canif) = {"CANIF", cmd_canif, "CanIf stats; EVB rx <channel> <0|1>"};
#endif
