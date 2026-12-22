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
#include <string.h>

#include "pderr.h"
#include "pdiox.h"

typedef union {
	struct {
		uint32_t lost     : 1; //can_id_ping not recv
	};

	uint32_t etypes;
} iox_status_t;

int can_idx = CAN_IDX_IOX;
static cnsl_fifo_t iox_cnsl_can = {
	.rx_fifo_sz = 256,
	.tx_fifo_sz = 8,
	.tx_timeout_ms = 10,
};

static iox_status_t iox_status;
static can_msg_t iox_msg_tx;
static can_cmd_gpio_t iox_req_gpio_para;

const sys_emsg_t sys_emsg_list[] = {
	{PDERR_LOST,        "LOST"},
	{PDERR_ESTP,        "ESTOP"},

	//end of list
	{PDERR_OK,          "OK"},
};

void iox_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg);

static int iox_can_send(void)
{
	int ecode = -1;
	time_t deadline = time_get(10);

	sys_verify(!iox_status.lost);
	ecode = 0;
	while(time_left(deadline) > 0) {
		sys_verify(bsp_can->send(&iox_msg_tx));
		//sys_update();
	}

	ecode = -1;
error:
	if(ecode) iox_status.lost = 1;
	return ecode;
}

//note: may send fail in case tx fifo empty
int iox_report_status(void)
{
	if(0) {
	}
	else {
		iox_msg_tx.id  = CAN_ID_ACK(CAN_REQ_GPIO, can_idx);
		iox_msg_tx.dlc = sizeof(can_ack_gpio_t);

		//fill the report contents
		#define iox_rpt ((can_ack_gpio_t *)(iox_msg_tx.data))
		iox_rpt->gpio     = bsp_get_gpio_all();
	}

	iox_can_send();
	return 0;
}

int iox_set_gpio(int idx, int yes)
{
	int ecode = -1;
	sys_verify(CH_IS_IOX(idx));
	idx -= IOX_CH_START;
	ecode = bsp_set_gpio(idx, yes);

error:
	return ecode;
}

static int iox_on_ping_timeout(void)
{
	iox_status.lost = 1;
//#if CONFIG_BOARD_ERP > 3843
//		led_y(LED_ERR);
//#endif
	iox_set_gpio(BSP_GPO_RL, 1);

	sys_irq_state_t irq_state1 = sys_irq_save();
	bsp_init_can();
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, iox_on_can_rx_isr);
	sys_irq_restore(irq_state1);
	return 0;
}

static int iox_on_ping(void)
{
	if(iox_status.lost) {
		iox_status.lost = 0;
#if CONFIG_BOARD_ERP > 3843
		led_n(LED_ERR);
#endif
		iox_set_gpio(BSP_GPO_RL, 0);
	}
	iox_msg_tx.id  = CAN_ID_ACK(CAN_REQ_PING, can_idx);
	iox_msg_tx.dlc = sizeof(can_ack_ping_t);
	#define ack_ping ((can_ack_ping_t *)(iox_msg_tx.data))
	ack_ping->ecode = sys_ecode;
	iox_can_send();
	iox_report_status();
	sys_alarm(PING_TIMEOUT_MS, iox_on_ping_timeout);
	return 0;
}

static int iox_on_req_uuid(void)
{
	int uuid = sys_uuid();
	memcpy(iox_msg_tx.data, &uuid, sizeof(uuid));

	iox_msg_tx.id  =CAN_ID_ACK(CAN_REQ_UUID, can_idx);
	iox_msg_tx.dlc = sizeof(uuid);
	iox_can_send();
	return 0;
}

static int iox_on_req_gpio(void)
{
	sys_irq_state_t irq_state2 = sys_irq_save();
	int idx = iox_req_gpio_para.idx;
	int yes = iox_req_gpio_para.yes;
	sys_irq_restore(irq_state2);

	sys_verify(CH_IS_IOX(idx));
	iox_set_gpio(idx, yes);
	iox_report_status();

error:
	return 0;
}

static int iox_on_cnsl_cmd(can_msg_t *msg)
{
	buf_push(&iox_cnsl_can.rx_fifo, msg->data, msg->dlc);
	return 0;
}

static int iox_on_cnsl_ack(const uint8_t *data, int bytes)
{
	iox_msg_tx.id  = CAN_ID_ACK(CAN_REQ_CNSL, can_idx);
	iox_msg_tx.dlc = bytes;
	memcpy(iox_msg_tx.data, data, bytes);
	iox_can_send();
	return 0;
}

void iox_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	int cmd = CAN_CMD(msg->id);
	int slt = CAN_IDX(msg->id);
	sys_verify((slt == 0) || (slt == can_idx));

	switch(cmd) {
	case CAN_CMD_PING:
		sys_alarm(0, iox_on_ping);
		break;
	case CAN_CMD_CNSL:
		sys_verify(slt == can_idx);
		iox_on_cnsl_cmd(msg);
		break;
	case CAN_CMD_UUID:
		sys_alarm(0, iox_on_req_uuid);
		break;
	case CAN_CMD_GPIO:
		sys_verify(msg->dlc == sizeof(can_cmd_gpio_t));
		memcpy(&iox_req_gpio_para, msg->data, sizeof(can_cmd_gpio_t));
		sys_alarm(0, iox_on_req_gpio);
		break;
	default:
		sys_verify(1 == 0);
	}

error:
	return;
}

static void iox_init(void)
{
	memset(&iox_msg_tx, 0x00, sizeof(can_msg_t));
	iox_status.etypes = 0;

	//cnsl init
	cmd_opt_prefix("iox_");
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, iox_on_can_rx_isr);
	iox_cnsl_can.tx = iox_on_cnsl_ack;
	console_t *console = console_register_fifo(&iox_cnsl_can, "CAN");
	shell_register_ex(console,
		iox_cnsl_can.rx_fifo_sz,
		iox_cnsl_can.rx_fifo_sz,
		SHELL_CONFIG_MUTE
	);

	sys_emsg = NULL; //force to use sys_emsg_list
	sys_alarm(5000, iox_on_ping_timeout);
}

static int iox_error_clear(void)
{
	sys_ecode = 0;
	return 0;
}

static int iox_error(int ecode)
{
	if(ecode > sys_ecode) {
		sys_ecode = ecode;
		if(ecode == PDERR_ESTP) iox_report_status();
	}
	sys_alarm(1000, iox_error_clear);
	return 0;
}

static void iox_update(void)
{
	//todo error process
	if(iox_status.lost ) iox_error(PDERR_LOST);
}

int main(void)
{
	sys_init();
	bsp_init();
	iox_init();
	__enable_interrupt();
	while(1) {
		sys_update();
		bsp_update();
		iox_update();
	}
}
