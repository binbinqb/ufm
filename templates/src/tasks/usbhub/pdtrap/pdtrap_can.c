/**
 *  \file test.c
 *  \brief Brief description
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
#include <string.h>
#include "pdtrap.h"
#include "ulp/scope.h"

typedef union {
	struct {
		uint32_t lost     : 1; //can_id_ping not recv
	};

	uint32_t etypes;
} trap_status_t;

int can_idx __nvm = CAN_IDX_1;

static cnsl_can_t *trap_can_cnsl;
static trap_status_t trap_status;
static can_msg_t trap_txmsg;

const sys_emsg_t sys_emsg_list[] = {
	{PDERR_LOST,        "LOST"},
	{PDERR_ESTP,        "ESTOP"},

	//end of list
	{PDERR_OK,          "OK"},
};

static int trap_can_send(void)
{
	int ecode = -1;
	time_t deadline = time_get(10);

	sys_verify(!trap_status.lost);
	ecode = 0;
	while(time_left(deadline) > 0) {
		sys_verify(bsp_can->send(&trap_txmsg));
		//sys_update();
	}

	ecode = -1;
error:
	if(ecode) trap_status.lost = 1;
	return ecode;
}

//note: may send fail in case tx fifo empty
static void trap_report_status(void)
{
}

static int trap_on_ping_timeout(void)
{
	trap_status.lost = 1;
	return 0;
}

static int trap_on_ping(void)
{
	trap_status.lost = 0;
	trap_txmsg.id  = CAN_ID_ACK(CAN_REQ_PING, can_idx);
	trap_txmsg.dlc = sizeof(can_ack_ping_t);
	#define ack_ping ((can_ack_ping_t *)(trap_txmsg.data))
	ack_ping->ecode = sys_ecode;
	trap_can_send();
	trap_report_status();
	sys_alarm(PING_TIMEOUT_MS, trap_on_ping_timeout);
	return 0;
}

static int trap_on_req_uuid(void)
{
	int uuid = sys_uuid();
	memcpy(trap_txmsg.data, &uuid, sizeof(uuid));

	trap_txmsg.id  =CAN_ID_ACK(CAN_REQ_UUID, can_idx);
	trap_txmsg.dlc = sizeof(uuid);
	trap_can_send();
	return 0;
}

//response to cmdline from can bus
static int trap_can_cnsl_on_rx(can_msg_t *msg)
{
	return trap_can_cnsl ? console_fifo_fill(
		&trap_can_cnsl->fifo,
		msg->data,
		msg->dlc
	) : -1;
}

static int trap_can_cnsl_on_tx(const void *data, int bytes)
{
	trap_txmsg.id  = CAN_ID_ACK(CAN_REQ_CNSL, can_idx);
	trap_txmsg.dlc = bytes;
	memcpy(trap_txmsg.data, data, bytes);
	trap_can_send();
	return 0;
}

void trap_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	int cmd = CAN_CMD(msg->id);
	int slt = CAN_IDX(msg->id);
	sys_verify((slt == 0) || (slt == can_idx));

	switch(cmd) {
	case CAN_CMD_PING:
		sys_alarm(0, trap_on_ping);
		break;
	case CAN_CMD_CNSL:
		sys_verify(slt == can_idx);
		trap_can_cnsl_on_rx(msg);
		break;
	case CAN_CMD_UUID:
		sys_alarm(0, trap_on_req_uuid);
		break;
	case CAN_CMD_CAPW:
		if(msg->dlc == sizeof(can_cmd_capw_t)) {
			can_cmd_capw_t prop;
			memcpy(&prop, msg->data, sizeof(prop));
			scope_prop_set(SCOPE_DEPTH, prop.depth);
			scope_prop_set(SCOPE_DTMS , prop.dtms );
		}
		scope_start();
		break;
	default:
		sys_verify(1 == 0);
	}

error:
	return;
}

static int trap_error_clear(void)
{
	sys_ecode = 0;
	led_off(LED_ERR);
	return 0;
}

static int trap_error(int ecode)
{
	if(ecode > sys_ecode) {
		sys_ecode = ecode;
		if(ecode == PDERR_ESTP) trap_report_status();
		led_on(LED_ERR);
	}
	sys_alarm(1000, trap_error_clear);
	return 0;
}


void trap_can_update(void)
{
	//todo error process
	if(trap_status.lost ) trap_error(PDERR_LOST);
}

void trap_can_init(void)
{
	memset(&trap_txmsg, 0x00, sizeof(can_msg_t));
	trap_status.etypes = 0;

	//cnsl init
	cmd_opt_prefix("trap_");
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, trap_on_can_rx_isr);
	trap_can_cnsl = console_register_can(trap_can_cnsl_on_tx, "CAN");
	shell_register_can(trap_can_cnsl);

	sys_emsg = NULL; //force to use sys_emsg_list
	sys_alarm(5000, trap_on_ping_timeout);
}
