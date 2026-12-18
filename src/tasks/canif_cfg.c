#include "canif.h"
#include "canif_cfg.h"
#include <string.h>
#if CONFIG_DBC == 1
#if CONFIG_EVB_RTE == 1
#include "dbc_bindings.h"
#include "app_signals.h"
#else
#include "../mid/dbc/generated/dbc_bindings.h"
#endif
#endif
#if CONFIG_UDS == 1
#include "../mid/uds/user/uds_service10.h"
#include "../mid/uds/user/uds_service22.h"
#include "../mid/uds/user/uds_service3E.h"
#include "version.h"
#endif
#if CONFIG_CANIF_CMD == 1 && CONFIG_LIB_SHELL == 1
#include "shell/cmd.h"
#endif

#if CONFIG_DRIVER_CAN0 != 1 || CONFIG_DRIVER_CAN1 != 1
#error EVB CanIf needs CAN0 and CAN1
#endif
#if CONFIG_UDS == 1 && CONFIG_ISOTP != 1
#error UDS needs ISO-TP
#endif

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define STD_DATA (CAN_MSK_IDE | CAN_MSK_RTR | CAN_MSK_SID)
static canif_channel_t ports[] = {{.bus = &can0}, {.bus = &can1}};
#if CONFIG_DBC == 1
static canif_rx_fence_t dbc_rx_fence[COUNT(ports)];
#endif
static uint32_t last_ms;

#if CONFIG_DBC == 1
/* Optional bench UI. Keep the protocol-specific mapping out of generated files. */
#if CONFIG_DBC_BENCH == 1 && CONFIG_EVB_RTE != 1 && CONFIG_CANIF_CMD == 1 && CONFIG_LIB_SHELL == 1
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

static bool send_reply(unsigned ch)
{
	return ch == 0 ? send_reply_can0() : send_reply_can1();
}

static uint32_t bench_valid_count(unsigned ch)
{
	return ch == 0 ? can0_bench_request_valid_count : can1_bench_request_valid_count;
}

static void bench_print(unsigned ch)
{
	if (ch == 0) {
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

static DbcComm_TxResult dbc_send(DbcComm_CanNodeType node, const DbcComm_CanMsgType *m,
                                bool latest_only)
{
    if (m->length > sizeof(m->data))
    {
        return DBC_TX_INVALID;
    }
    can_msg_t frame = {.id = m->id, .dlc = m->length, .ide = m->extended, .rtr = m->remote};
    memcpy(frame.data, m->data, m->length);
    const canif_tx_result_t result = latest_only ? canif_send_latest(node, &frame)
                                                 : canif_send(node, &frame);
    switch (result)
    {
    case CANIF_TX_ACCEPTED: return DBC_TX_ACCEPTED;
    case CANIF_TX_BUSY:     return DBC_TX_BUSY;
    case CANIF_TX_OFFLINE:  return DBC_TX_OFFLINE;
    default:               return DBC_TX_INVALID;
    }
}

static void dbc_receive(unsigned ch, const can_msg_t *m, uint32_t received_ms)
{
#if CONFIG_UDS == 1
	if (!m->ide && ch == 0 && (m->id == EVB_DIAG_PHYS || m->id == EVB_DIAG_FUNC))
		return;
#endif
	if (!dbc_bind_rx_enabled((DbcComm_CanNodeType)ch))
		return;
	DbcComm_CanMsgType frame = {.id = m->id, .length = m->dlc, .extended = m->ide, .remote = m->rtr};
	memcpy(frame.data, m->data, m->dlc);
	uint32_t age = last_ms - received_ms;
	/* An IRQ may enqueue a fresh frame just after this loop sampled last_ms. */
	if (age > INT32_MAX)
		age = 0;
	dbc_bind_receive_timed((DbcComm_CanNodeType)ch, &frame, age, received_ms);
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
static unsigned diag_rx;

static int64_t diag_time(void)
{
	return uds.timeStamp_ms;
}

static int8_t diag_send(uint32_t id, const uint8_t *data, uint8_t len)
{
	if (len > 8 || id != EVB_DIAG_RESP)
		return ISOTP_RET_ERROR;
	can_msg_t m = {.id = id, .dlc = len};
	memcpy(m.data, data, len);
	return canif_send(0, &m) ? ISOTP_RET_ERROR : ISOTP_RET_OK;
}

static void diag_receive(unsigned ch, const can_msg_t *m)
{
	/* Functional requests must fit a single frame. */
	if (m->dlc < 2 || (m->id == EVB_DIAG_FUNC && (m->data[0] >> 4)))
		return;
	++diag_rx;
	IsoTp_HandleIncomingCanMsg(&uds.isotp, m->id, m->data, m->dlc);
	/* Consume each completed request before dispatching another queued frame. */
	Uds_Run(&uds);
}
#endif

static const canif_route_t routes[] = {
#if CONFIG_DBC == 1
	{.channel = 0, .mask = CAN_MSK_RTR, .receive_timed = dbc_receive,
	 .rx_fence = &dbc_rx_fence[0]},
	{.channel = 1, .mask = CAN_MSK_RTR, .receive_timed = dbc_receive,
	 .rx_fence = &dbc_rx_fence[1]},
#endif
#if CONFIG_UDS == 1
	{.channel = 0, .cid = EVB_DIAG_PHYS, .mask = STD_DATA, .receive = diag_receive},
	{.channel = 0, .cid = EVB_DIAG_FUNC, .mask = STD_DATA, .receive = diag_receive},
#endif
	{0} /* sentinel */
};

#if CONFIG_DBC == 1
/* DbcComm owns validity; CanIf only excludes software-queued frames. */
static bool set_dbc_rx(unsigned channel, bool enable)
{
    if (channel >= COUNT(ports))
    {
        return false;
    }

    const DbcComm_CanNodeType node = (DbcComm_CanNodeType)channel;
    if (enable != dbc_bind_rx_enabled(node))
    {
        if (enable && !canif_rx_fence_arm(channel, &dbc_rx_fence[channel]))
        {
            return false;
        }
        dbc_bind_enable_rx(node, enable);
    }
    return true;
}
#endif

int evb_canif_init(void)
{
#if CONFIG_DBC == 1
	dbc_bind_init_checked(dbc_send);
#if CONFIG_EVB_RTE == 1
	app_signal_init();
#endif
#endif
#if CONFIG_UDS == 1
	const Uds_ParamsType server = {
		.isotpParams = {
			.framePadding = true, .blockSize = 8,
			.recvPhysId = EVB_DIAG_PHYS, .recvFuncId = EVB_DIAG_FUNC, .sendid = EVB_DIAG_RESP,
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
#endif
	last_ms = time_get(0);
	const int result = canif_init(ports, COUNT(ports), routes, COUNT(routes) - 1);
	if (result != 0)
		return result;

#if CONFIG_DBC == 1
	for (unsigned i = 0; i < COUNT(ports); ++i) {
		if (!set_dbc_rx(i, true))
			return -1;
		dbc_bind_enable_tx((DbcComm_CanNodeType)i, true);
	}
#endif
	return 0;
}

uint32_t evb_canif_rx_run(void)
{
	uint32_t now = time_get(0);
	uint32_t elapsed = now - last_ms;
	if (now != last_ms) {
		for (unsigned i = 0; i < COUNT(ports); ++i) {
			can_status_t s;
			if (!ports[i].bus->status(&s)) {
				ports[i].bus_off = s.state >= CAN_NODE_BUS_OFF;
				if (ports[i].bus_off) {
					ports[i].tx_drop += ports[i].pending;
					ports[i].pending = 0;
				}
			}
		}
		last_ms = now;
#if CONFIG_UDS == 1
		for (uint32_t tick = 0; tick < elapsed; ++tick)
			Uds_Tick(&uds);
#endif
#if CONFIG_DBC == 1
		dbc_bind_rx_elapsed(elapsed);
#endif
	}
#if CONFIG_UDS == 1
	Uds_Run(&uds);
#endif
	canif_rx_run();
#if CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
	app_signal_tick(now);
#endif
	return elapsed;
}

void evb_canif_tx_run(uint32_t elapsed)
{
#if CONFIG_DBC == 1
	if (elapsed)
		dbc_bind_tx_elapsed(elapsed);
#endif
	canif_tx_run();
}

#if CONFIG_CANIF_CMD == 1 && CONFIG_LIB_SHELL == 1
static int cmd_canif(int argc, char **argv)
{
#if CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
	if (argc == 3 && !strcmp(argv[1], "tx") &&
	    (!strcmp(argv[2], "0") || !strcmp(argv[2], "1"))) {
		for (unsigned i = 0; i < COUNT(ports); ++i)
			dbc_bind_enable_tx((DbcComm_CanNodeType)i, argv[2][0] == '1');
	}
	if (argc == 4 && !strcmp(argv[1], "rx") &&
	    (!strcmp(argv[2], "0") || !strcmp(argv[2], "1")) &&
	    (!strcmp(argv[3], "0") || !strcmp(argv[3], "1"))) {
		const unsigned channel = (unsigned)(argv[2][0] - '0');
		const bool enable = argv[3][0] == '1';
		if (!set_dbc_rx(channel, enable))
			cmd_return_e_exec("DBC RX unavailable");
		printf("CAN%u DBC RX=%u\n", channel, (unsigned)enable);
	}
	printf("RTE flush_errors=%u\n", dbc_can0.packErrors + dbc_can1.packErrors);
#endif
#if CONFIG_DBC == 1 && CONFIG_DBC_BENCH == 1 && CONFIG_EVB_RTE != 1
	if (argc == 3 && !strcmp(argv[1], "send") &&
	    (!strcmp(argv[2], "0") || !strcmp(argv[2], "1"))) {
		unsigned ch = argv[2][0] - '0';
		if (!bench_valid_count(ch))
			cmd_return_e_cnds("no DBC test frame");
		unsigned drops = ports[ch].tx_drop;
		if (!send_reply(ch) || drops != ports[ch].tx_drop)
			cmd_return_e_exec("TX unavailable");
		cmd_return("CAN%u queued", ch);
	}
#endif
	for (unsigned i = 0; i < COUNT(ports); ++i) {
		canif_channel_t *p = &ports[i];
		printf("CAN%u rx=%u tx=%u pending=%u drop=%u/%u off=%u", i,
			p->received, p->submitted, p->pending, p->rx_drop, p->tx_drop, p->bus_off);
#if CONFIG_DBC == 1 && CONFIG_DBC_BENCH == 1 && CONFIG_EVB_RTE != 1
		bench_print(i);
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
