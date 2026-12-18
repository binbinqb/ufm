/**
 *  2022-07-20 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/74hct595.h"
#include "ulp/spi.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "hvplc.h"
#include <string.h>
#include <stdarg.h>
#include "common/compiler.h"

static char plc_slot;
static can_msg_t plc_msg_shared;
static cnsl_can_t *plc_can_cnsl;

static can_msg_t plc_cmd_test;
static can_msg_t plc_cmd_gpio;
static can_msg_t plc_rpt_ping;
static can_msg_t plc_rpt_cnsl;

#define cmd_test ((can_cmd_test_t *) plc_cmd_test.data)
#define cmd_gpio ((can_cmd_gpio_t *) plc_cmd_gpio.data)
#define rpt_ping ((can_rpt_plc_t  *) plc_rpt_ping.data)

/*
plc_can_send(msg)                 --- loop forever until msg sent
plc_can_send(msg, timeout_ms)     --- send at most timeout_ms
plc_can_send(msg, 0)              --- loop forever until msg sent
plc_can_send(msg, -1)             --- send once
*/

#define plc_can_send(...) \
	__plc_can_send(COUNT_ARGS(__VA_ARGS__), __VA_ARGS__)

//0->loop forever
static int __plc_can_send(int argc, ...)
{
	const can_msg_t *msg;
	va_list args;
	va_start(args, argc);

	msg = (const can_msg_t *) va_arg(args, const can_msg_t *);
	int timeout_ms = (argc > 1) ? va_arg(args, int) : 0;
	time_t deadline = time_get(timeout_ms);

	while(bsp_can->send(msg)) {
		//wait until timeout_ms expired
		if(timeout_ms > 0) {
			if(time_left(deadline) < 0)
				break;
		}

		//do not wait
		if(timeout_ms < 0)
			break;
	}

	va_end(args);
	return 0;
}

static void plc_can_send_cmd_estop_to_all(void)
{
	plc_msg_shared.id  = CAN_CMD_ESTP;
	plc_msg_shared.dlc = 0;
	plc_can_send(&plc_msg_shared, -1);
}

static int plc_can_on_ping_timeout(void)
{
	led_on(LED_ERR);
	plc_status.lost_ping = 1;
	return 0;
}

int plc_can_report_status(void)
{
	rpt_ping->gpio     = bsp_gpio_get_all();
	rpt_ping->has_warn = plc_status.wdt_timeout;
	rpt_ping->estop    = plc_status.estop;
	rpt_ping->test_ng  = plc_status.test_ng;
	rpt_ping->test_end = plc_status.test_end;
#if WITH_EEPROM == 1
	rpt_ping->pressed  = bsp_eedat.pressed;
#endif

	plc_can_send(&plc_rpt_ping);
	return 0;
}

int plc_can_report_name(void)
{
	int bytes;
	sys_verify(plc_name[0] != '?');

	bytes = strlen(plc_name);
	memcpy(plc_msg_shared.data, plc_name, bytes);

	plc_msg_shared.id  = CAN_RPT_NAME | plc_slot;
	plc_msg_shared.dlc = bytes;
	plc_can_send(&plc_msg_shared);

error:
	return 0;
}

static int plc_can_report_uuid(void)
{
	uint32_t uuid = sys_uuid();
	memcpy(plc_msg_shared.data, &uuid, sizeof(uuid));

	plc_msg_shared.id  = CAN_RPT_UUID | plc_slot;
	plc_msg_shared.dlc = sizeof(uuid);
	plc_can_send(&plc_msg_shared);
	return 0;
}

static int plc_can_on_ping(void)
{
	led_off(LED_ERR);
	plc_status.lost_ping = 0;
	sys_alarm(CAN_PING_TIMEOUT_MS, plc_can_on_ping_timeout);
	plc_can_report_status();
	return 0;
}

static int plc_can_on_req_test(void)
{
	plc_sql_id = cmd_test->sql_id;
	plc_status.test_end = 0;
	return 0;
}

static int plc_can_on_req_gpio(void)
{
	sys_verify(cmd_gpio->jig == plc_config.used_as_jig);
	bsp_gpio_set(cmd_gpio->idx, cmd_gpio->yes);
error:
	return 0;
}

static void plc_can_on_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	int cmd = CAN_MSG(msg->id);
	int dst = CAN_IDX(msg->id);
	if(dst) sys_verify(dst == plc_slot);

	switch(cmd) {
	case CAN_CMD_PING:
		sys_alarm(0, plc_can_on_ping);
		break;
	case CAN_CMD_ESTP:
		break;
	case CAN_CMD_CNSL:
		console_fifo_fill(&plc_can_cnsl->fifo, msg->data, msg->dlc);
		break;
	case CAN_CMD_GPIO:
		sys_verify(msg->dlc == sizeof(can_cmd_gpio_t));
		memcpy(&plc_cmd_gpio, msg->data, sizeof(can_cmd_gpio_t));
		sys_alarm(0, plc_can_on_req_gpio);
		break;
	case CAN_CMD_NAME:
		sys_alarm(0, plc_can_report_name);
		break;
	case CAN_CMD_UUID:
		sys_alarm(0, plc_can_report_uuid);
		break;
	case CAN_CMD_TEST:
		sys_verify(msg->dlc == sizeof(can_cmd_test_t));
		memcpy(&plc_cmd_test, msg->data, sizeof(can_cmd_test_t));
		sys_alarm(0, plc_can_on_req_test);
		break;
	case CAN_CMD_XALL: //used by slot cards
		break;
	default:
		sys_verify(1 == 0);
	}

error:
	return;
}

static int plc_can_on_cnsl_resp(const void *data, int bytes)
{
	plc_rpt_cnsl.dlc = bytes;
	memcpy(plc_rpt_cnsl.data, data, bytes);
	plc_can_send(&plc_rpt_cnsl);
	return 0;
}

static int plc_can_on_tick(void)
{
	if(plc_status.estop)
		plc_can_send_cmd_estop_to_all();

	return 1000;
}

static int plc_can_cfg(void)
{
	can_filter_t filter_list[] = {
		{.cid = CAN_CMD_PING | 0x000000, .msk = 0x70F},
		{.cid = CAN_CMD_PING | plc_slot, .msk = 0x70F},
	};

	return bsp_can->filt(
		filter_list,
		sizeof(filter_list)/sizeof(filter_list[0])
	);
}

void plc_can_init(void)
{
	memset(&plc_rpt_cnsl, 0x00, sizeof(can_msg_t));
	memset(&plc_rpt_ping, 0x00, sizeof(can_msg_t));

	plc_slot = plc_config.used_as_jig ? HVT_IDX_JIG : HVT_IDX_PLC;
	plc_rpt_cnsl.id  = CAN_RPT_CNSL | plc_slot;
	plc_rpt_ping.id  = CAN_RPT_PING | plc_slot;
	plc_rpt_ping.dlc = sizeof(can_rpt_plc_t);

	cmd_opt_prefix(plc_config.used_as_jig ? "jig_" : "plc_");
	plc_can_cnsl = console_register_can(plc_can_on_cnsl_resp, "CAN");
	shell_register_can(plc_can_cnsl);

	can_cmd = bsp_can;
	can_cfg_t cfg = CAN_CFG_DEF;
	cfg.baud = CAN_BAUD;
	bsp_can->init(&cfg);
	plc_can_cfg();

	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, plc_can_on_rx_isr);
	sys_alarm(CAN_PING_TIMEOUT_MS, plc_can_on_ping_timeout);
	sys_alarm(1000, plc_can_on_tick);
}

void plc_can_update(void)
{
}
