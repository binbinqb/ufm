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
#include "pdplc_aux.h"
#include "ch32f20x.h"
#include "ch32f20x_gpio.h"

typedef union {
	struct {
		uint32_t estop    : 1; //estop button is pressed, highest priority
		uint32_t lost     : 1; //can_id_ping not recv
	};

	uint32_t etypes;
} aux_status_t;

int can_idx = CAN_IDX_AUX;
static cnsl_fifo_t aux_cnsl_can = {
	.rx_fifo_sz = 256,
	.tx_fifo_sz = 8,
	.tx_timeout_ms = 10,
};

static aux_status_t aux_status;
static can_msg_t aux_msg_tx;
static can_cmd_gpio_t aux_req_gpio_para;

const sys_emsg_t sys_emsg_list[] = {
	{PDERR_LOST,        "LOST"},
	//end of list
	{PDERR_OK,          "OK"},
};

void aux_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg);

static int aux_can_send(void)
{
	int ecode = -1;
	time_t deadline = time_get(10);

	sys_verify(!aux_status.lost);
	ecode = 0;
	while(time_left(deadline) > 0) {
		sys_verify(bsp_can->send(&aux_msg_tx));
		//sys_update();
	}

	ecode = -1;
error:
	if(ecode) aux_status.lost = 1;
	return ecode;
}

//note: may send fail in case tx fifo empty
static void aux_report_status(void)
{
	if(aux_status.estop) {
		aux_msg_tx.id  = CAN_ID_CMD(CAN_REQ_ESTP, can_idx);
		aux_msg_tx.dlc = 0;
	}

	aux_msg_tx.id  = CAN_ID_ACK(CAN_REQ_GPIO, can_idx);
	aux_msg_tx.dlc = sizeof(can_ack_gpio_t);

	//fill the report contents
	#define aux_rpt ((can_ack_gpio_t *)(aux_msg_tx.data))
	aux_rpt->gpio     = bsp_get_gpio_all();
	aux_rpt->estop    = aux_status.estop;
	aux_can_send();
}

static int aux_on_ping_timeout(void)
{
	aux_status.lost = 1;
	led_on(LED_ERR);
	sys_irq_state_t irq_state1 = sys_irq_save();
	bsp_init_can(); //retry ...
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, aux_on_can_rx_isr);
	sys_irq_restore(irq_state1);
	return PING_TIMEOUT_MS;
}

static int aux_on_ping(void)
{
	if(aux_status.lost) {
		aux_status.lost = 0;
		led_off(LED_ERR);
	}
	aux_msg_tx.id  = CAN_ID_ACK(CAN_REQ_PING, can_idx);
	aux_msg_tx.dlc = sizeof(can_ack_ping_t);
	#define ack_ping ((can_ack_ping_t *)(aux_msg_tx.data))
	ack_ping->ecode = sys_ecode;
	aux_can_send();
	aux_report_status();
	sys_alarm(PING_TIMEOUT_MS, aux_on_ping_timeout);
	return 0;
}

static int aux_on_req_uuid(void)
{
	int uuid = sys_uuid();
	memcpy(aux_msg_tx.data, &uuid, sizeof(uuid));

	aux_msg_tx.id  =CAN_ID_ACK(CAN_REQ_UUID, can_idx);
	aux_msg_tx.dlc = sizeof(uuid);
	aux_can_send();
	return 0;
}

static int aux_on_req_gpio(void)
{
	sys_irq_state_t irq_state2 = sys_irq_save();
	int idx = aux_req_gpio_para.idx;
	int yes = aux_req_gpio_para.yes;
	sys_irq_restore(irq_state2);

	sys_verify(CH_IS_AUX(idx));
	bsp_set_gpio(idx, yes);
	aux_report_status();

error:
	return 0;
}

static int aux_on_cnsl_cmd(can_msg_t *msg)
{
	buf_push(&aux_cnsl_can.rx_fifo, msg->data, msg->dlc);
	return 0;
}

static int aux_on_cnsl_ack(const uint8_t *data, int bytes)
{
	aux_msg_tx.id  = CAN_ID_ACK(CAN_REQ_CNSL, can_idx);
	aux_msg_tx.dlc = bytes;
	memcpy(aux_msg_tx.data, data, bytes);
	aux_can_send();
	return 0;
}

void aux_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	int cmd = CAN_CMD(msg->id);
	int slt = CAN_IDX(msg->id);
	sys_verify((slt == 0) || (slt == can_idx));

	switch(cmd) {
	case CAN_CMD_PING:
		sys_alarm(0, aux_on_ping);
		break;
	case CAN_CMD_CNSL:
		sys_verify(slt == can_idx);
		aux_on_cnsl_cmd(msg);
		break;
	case CAN_CMD_UUID:
		sys_alarm(0, aux_on_req_uuid);
		break;
	case CAN_CMD_GPIO:
		sys_verify(msg->dlc == sizeof(can_cmd_gpio_t));
		memcpy(&aux_req_gpio_para, msg->data, sizeof(can_cmd_gpio_t));
		sys_alarm(0, aux_on_req_gpio);
		break;
	default:
		sys_verify(1 == 0);
	}

error:
	return;
}

static void aux_init(void)
{
	memset(&aux_msg_tx, 0x00, sizeof(can_msg_t));
	aux_status.etypes = 0;

	//cnsl init
	cmd_opt_prefix("aux_");
	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, aux_on_can_rx_isr);
	aux_cnsl_can.tx = aux_on_cnsl_ack;
	console_t *console = console_register_fifo(&aux_cnsl_can, "CAN");
	shell_register_ex(console,
		aux_cnsl_can.rx_fifo_sz,
		aux_cnsl_can.rx_fifo_sz,
		SHELL_CONFIG_MUTE
	);

	sys_emsg = NULL; //force to use sys_emsg_list
	sys_alarm(PING_TIMEOUT_MS, aux_on_ping_timeout);
}

static int aux_error_clear(void)
{
	sys_ecode = 0;
	return 0;
}

/*yes = 0 is used to clear the error*/
static int aux_error(int ecode, int yes)
{
	if(yes) {
		if(ecode > sys_ecode) {
			sys_ecode = ecode;
		}
		sys_alarm(1000, aux_error_clear);
	}
	else {
		if(sys_ecode == ecode) {
			sys_ecode = 0;
		}
	}

	return 0;
}

static void aux_update(void)
{
	//estop process
	int estop = bsp_get_gpio(BSP_GPI_EMG);
	if(estop != aux_status.estop) {
		aux_status.estop = estop;
		if(estop) aux_report_status();
	}

	//todo error process
	aux_error(PDERR_LOST, aux_status.lost);
}

int main(void)
{
	sys_init();
	/*cold start? wait for WRB2405 power-up(which supplies
	ca-3722hs & cos1042t/3) or can_init() fails, then system
	will deadloop at can_send(). according to experiment, delay
	100mS still not works */
	#define _RCC_PORRSTF (1 << 27)
	#define _RCC_RMVF (1 << 24)
	if(RCC->RSTSCKR & _RCC_PORRSTF) {
		RCC->RSTSCKR |= _RCC_RMVF;
		mdelay(500); //wait for wrb2405 power-up
	}

	bsp_init();
	aux_init();
	__enable_interrupt();
	while(1) {
		sys_update();
		bsp_update();
		aux_update();
	}
}
