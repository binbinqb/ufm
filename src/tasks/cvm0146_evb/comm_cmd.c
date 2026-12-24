#include "canif_cfg.h"
#include "shell/cmd.h"
#include <string.h>
#if CONFIG_DBC == 1
#include "dbc_bindings.h"
#endif

#if CONFIG_DBC == 1 && CONFIG_DBC_BENCH == 1 && CONFIG_EVB_RTE != 1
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

#if CONFIG_DBC == 1 && (CONFIG_EVB_RTE == 1 || CONFIG_DBC_BENCH == 1)
static bool binary_arg(const char *value)
{
	if (value[0] != '0' && value[0] != '1')
		return false;
	return value[1] == '\0';
}
#endif

static int cmd_canif(int argc, char **argv)
{
#if CONFIG_DBC == 1 && CONFIG_EVB_RTE == 1
	if (argc == 3 && !strcmp(argv[1], "tx") && binary_arg(argv[2])) {
		for (unsigned i = 0; i < comm_route_count; ++i) {
			const canif_route_t *route = &comm_routes[i];
			if (route->receive == comm_dbc_receive)
				dbc_bind_enable_tx((DbcComm_CanNodeType)route->channel, argv[2][0] == '1');
		}
	}
	if (argc == 4 && !strcmp(argv[1], "rx") && binary_arg(argv[2]) && binary_arg(argv[3])) {
		const unsigned channel = (unsigned)(argv[2][0] - '0');
		const bool enable = argv[3][0] == '1';
		bool found = false;
		for (unsigned i = 0; i < comm_route_count; ++i) {
			const canif_route_t *route = &comm_routes[i];
			if (route->channel == channel && route->receive == comm_dbc_receive) {
				found = comm_set_dbc_rx(route, enable);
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
	if (argc == 3 && !strcmp(argv[1], "send") && binary_arg(argv[2])) {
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
		const canif_channel_t *port = &comm_ports[i];
		printf("CAN%u rx=%u tx=%u pending=%u drop=%u/%u off=%u status_error=%u tx_errors=%u", port->channel,
			port->received, port->submitted, canif_tx_pending(port), port->rx_drop, port->tx_drop, (unsigned)port->bus_off, (unsigned)port->status_error, port->tx_errors);
#if CONFIG_DBC == 1 && CONFIG_DBC_BENCH == 1 && CONFIG_EVB_RTE != 1
		bench_print(port->channel);
#endif
		printf("\n");
	}
#if CONFIG_UDS == 1
	unsigned received;
	uint8_t session;
	comm_diag_debug_read(&received, &session);
	printf("CAN0 isotp_rx=%u session=%02X\n", received, (unsigned)session);
#endif
	return 0;
}
DECLARE_CMD(entry_canif) = {"CANIF", cmd_canif, "CanIf stats; EVB rx <channel> <0|1>"};
