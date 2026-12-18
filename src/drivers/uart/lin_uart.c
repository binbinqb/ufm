/*
 *  common lin bus driver, based on uart driver
 *  history:
 *	miaofng@2021-11-27 initial version
 *
 */

#include "ulp/sys.h"
#include "ulp/lin.h"
#include <string.h>
#include "common/bitops.h"

#define CONFIG_LIN_MSG_NR_MAX 16

typedef struct lin_mq_s {
	lin_msg_t msg;
	struct list_head list;
} lin_mq_t;

uint8_t lin_bus_pid(uint8_t pid)
{
	pid &= 0x3F;
	uint8_t parity0 = (((pid >> 0) ^ (pid >> 1) ^ (pid >> 2) ^ (pid >> 4)) ^ 0x00) & 0x01;
	uint8_t parity1 = (((pid >> 1) ^ (pid >> 3) ^ (pid >> 4) ^ (pid >> 5)) ^ 0x01) & 0x01;
	return (uint8_t)(pid | (parity0 << 6) | (parity1 << 7));
}

int lin_bus_sync(uart_bus_t *uart, uint8_t pid)
{
	pid = lin_bus_pid(pid);

	uart->send(LIN_CODE_BREAK);
	uart->send(LIN_CODE_SYNC);
	uart->send(pid);
	return 0;
}

uint8_t lin_bus_cksum(const void *data, int n)
{
	int cksum = 0;
	const uint8_t *p = data;
	for(int i = 0; i < n; i ++) {
		cksum += p[i];
		cksum -= cksum > 255 ? 255 : 0;
	}
	return (uint8_t) (~cksum);
}

uint8_t lin_bus_cksum_msg(const lin_msg_t *msg)
{
	uint8_t pid = lin_bus_pid(msg->pid);
	int cksum = msg->cst ? pid : 0;
	const uint8_t *p = msg->data;
	for(int i = 0; i < msg->dlc; i ++) {
		cksum += p[i];
		cksum -= cksum > 255 ? 255 : 0;
	}
	return (uint8_t) (~cksum);
}

uint8_t lin_bus_send(uart_bus_t *uart, const void *data, int n)
{
	uint8_t cksum = lin_bus_cksum(data, n);
	uart_send(uart, data, n);
	uart->send(cksum);
	return cksum;
}

uint8_t lin_bus_send_msg(uart_bus_t *uart, const lin_msg_t *msg)
{
	uint8_t cksum = lin_bus_cksum_msg(msg);
	uart_send(uart, msg->data, msg->dlc);
	uart->send(cksum);
	return cksum;
}

/*note: it is not thread safe!!!*/
static lin_mq_t *mq_malloc(lin_bus_t *lin)
{
	lin_mq_t *mq = NULL;
	//sys_assert(lin->free_sz >= 0);

	if(list_empty(&lin->free)) {
		if(lin->txq_sz + lin->rxq_sz + lin->free_sz < CONFIG_LIN_MSG_NR_MAX) {
			mq = sys_malloc(sizeof(lin_mq_t));
		}
		else {
			//oh no .. :( flush an oldest rx msg to handle it
			lin_recv(lin, NULL);
		}
	}

	if(!list_empty(&lin->free)) {
		mq = list_first_entry(&lin->free, lin_mq_t, list);
		list_del(&mq->list);
		lin->free_sz -= 1;
	}

	if(mq) {
		memset(mq, 0x00, sizeof(lin_mq_t));
		INIT_LIST_HEAD(&mq->list);
	}
	return mq;
}

/*note: it is not thread safe!!!*/
static void mq_free(lin_bus_t *lin, lin_mq_t *mq)
{
	list_move_tail(&mq->list, &lin->free);
	lin->free_sz ++;
}

static lin_mq_t *mq_search_by_pid(struct list_head *qhead, uint8_t pid)
{
	lin_mq_t *mq_searched = NULL;
	struct list_head *curr;
	list_for_each(curr, qhead) {
		lin_mq_t *mq = list_entry(curr, lin_mq_t, list);
		if(pid == mq->msg.pid) {
			mq_searched = mq;
			break;
		}
	}
	return mq_searched;
}

static int mq_send_isr(lin_bus_t *lin, lin_mq_t *mq)
{
	lin_msg_t *msg = &mq->msg;
	lin_bus_send_msg(lin->uart, msg);
	if(!msg->ovw) {
		mq_free(lin, mq);
		lin->txq_sz --;
	}
	return 0;
}

static int lin_rx_on_timeout(const void *para)
{
	uint8_t cksum;
	lin_bus_t *lin = (lin_bus_t *) para;
	lin_msg_t *msg = NULL;
	uart_bus_t *uart = lin->uart;
	lin_mq_t *mq = NULL;

	if(lin->rx_msg_over == NULL) { //timeout situation
		uart->ioctl(UART_IOCTL_IRQ_EN, 0);
		lin->rx_msg_over = lin->rx_msg_busy;
		lin->rx_msg_busy = NULL;
		uart->ioctl(UART_IOCTL_IRQ_EN, 1);
	}

	msg = lin->rx_msg_over;
	sys_verify(msg != NULL);
	sys_verify(msg->rx_stage == LIN_STAGE_DATA_OR_CKSUM);
	sys_verify(msg->dlc <= 9);
	sys_verify(bit_get(msg->pid, lin->filter)); //match the pid in filter

	msg->err = 1;
	msg->cst = 0;
	if(msg->dlc > 0) { //not only header
		msg->dlc -= 1;
		msg->cksum = msg->frame[msg->dlc];

		cksum = lin_bus_cksum_msg(msg);
		if(cksum != msg->cksum) {
			msg->cst = 1;
			cksum = lin_bus_cksum_msg(msg);
		}

		if(cksum == msg->cksum)
			msg->err = 0;
	}

	//mv the message to rxq
	uart->ioctl(UART_IOCTL_IRQ_EN, 0);
	mq = mq_malloc(lin);
	uart->ioctl(UART_IOCTL_IRQ_EN, 1);

	sys_verify(mq != NULL);
	INIT_LIST_HEAD(&mq->list);
	memcpy(&mq->msg, msg, sizeof(lin_msg_t));

	uart->ioctl(UART_IOCTL_IRQ_EN, 0);
	list_add_tail(&mq->list, &lin->rxq);
	lin->rxq_sz ++;
	uart->ioctl(UART_IOCTL_IRQ_EN, 1);

error:
	//msg->rx_stage = (uint8_t)LIN_STAGE_WAIT_BREAK;
	//memset(msg, 0x00, sizeof(lin_msg_t));
	if(msg) {
		uart->ioctl(UART_IOCTL_IRQ_EN, 0);
		lin->rx_msg_idle = msg;
		lin->rx_msg_over = NULL;
		uart->ioctl(UART_IOCTL_IRQ_EN, 1);
	}
	return 0;
}

static void lin_rx_on_finish_isr(lin_bus_t *lin)
{
	lin_stage_t rx_stage = LIN_STAGE_INVALID;
	lin_msg_t *msg = lin->rx_msg_busy;
	sys_verify(msg != NULL);
	rx_stage = (lin_stage_t) msg->rx_stage;
	sys_verify(rx_stage >= LIN_STAGE_DATA_OR_CKSUM);

	lin->rx_msg_over = msg;
	lin->rx_msg_busy = NULL;
	sys_alarm_ex(0, (const void *)lin_rx_on_timeout, (const void *)lin);
	msg = NULL;

error:
	if(msg == NULL) { //allocate new fifo for rx
		if(lin->rx_msg_idle) {
			lin->rx_msg_busy = lin->rx_msg_idle;
			lin->rx_msg_idle = NULL;
		}
	}
}

/*according to experiment:
RX:LBD55,25,00,00,00,00,00,00,00,00,DA,00,
    SYNC ID D0 D1 D2 D3 D4 D5 D6 D7 CK  \______note: this 0x00 belong to next frame

RX:LBD55,20,00,
RX:LBD55,A6,00,
RX:LBD55,85,00,00,00,00,01,00,00,00,79,00,
RX:LBD55,25,00,00,00,00,00,00,00,00,DA,00,
RX:LBD55,20,00,

note:
- there is a 0x00 before LBD!!!

rx ready:
- frame length >= 8 + 1(cksum)
- next LBD is received
- rx timeout
*/

static void lin_rx_isr(const uart_bus_t *uart, uint16_t data)
{
	int ecode = -1;
	lin_bus_t *lin = NULL;
	lin_msg_t *msg = NULL;
	lin_stage_t rx_stage = LIN_STAGE_INVALID;

	uart->ioctl(UART_IOCTL_PRIV_GET, &lin);
	if(data == LIN_CODE_BREAK) {
		//note: there is a 0x00 before LBD!!!
		msg = lin->rx_msg_busy;
		if(msg != NULL) {
			if(msg->dlc > 0) {
				if(msg->frame[msg->dlc - 1] == 0x00) {
					msg->dlc -= 1;
				}
			}
		}

		//process rx & request new rx fifo
		lin_rx_on_finish_isr(lin);

		//init state machine
		if(lin->rx_msg_busy) {
			memset(lin->rx_msg_busy, 0x00, sizeof(lin_msg_t));
			lin->rx_msg_busy->rx_stage = (uint8_t) LIN_STAGE_SYNC;
		}
		return;
	}

	msg = lin->rx_msg_busy;
	sys_verify(msg != NULL);
	rx_stage = (lin_stage_t) msg->rx_stage;
	sys_verify(rx_stage != LIN_STAGE_WAIT_BREAK);

	switch(rx_stage) {
	case LIN_STAGE_SYNC:
		ecode = -10;
		sys_verify(data == LIN_CODE_SYNC);
		msg->rx_stage = (uint8_t)LIN_STAGE_PID;
		break;
	case LIN_STAGE_PID:
		ecode = -20;
		sys_verify(data == lin_bus_pid(data & 0x3F));
		msg->pid = (uint8_t)(data & 0x3F);
		{ //match the pid in the send queue?
			lin_mq_t *mq = mq_search_by_pid(&lin->txq, msg->pid);
			if(mq != NULL) mq_send_isr(lin, mq);
		}
		msg->rx_stage = (uint8_t)LIN_STAGE_DATA_OR_CKSUM;
		break;
	case LIN_STAGE_DATA_OR_CKSUM:
		ecode = -30;
		sys_verify(msg->dlc <= 8); //0..7 + 1(cksum)
		msg->frame[msg->dlc ++] = (uint8_t) data;
		if(msg->dlc == 9) {
			lin_rx_on_finish_isr(lin);
			ecode = 0;
		}
		break;
	default:
		ecode = -40;
		sys_verify(1 == 0);
	}

	if(ecode) { //frame interval detection
		int timeout_ms = lin->rx_timeout_ms;
		sys_alarm_ex(timeout_ms, (const void *)lin_rx_on_timeout, (const void *)lin);
	}

	ecode = 0;
error:
	if(ecode) {
		if(msg != NULL) {
			msg->rx_stage = (uint8_t)LIN_STAGE_WAIT_BREAK;
			memset(msg, 0x00, sizeof(lin_msg_t));

			//only for debug purpose
			msg->cksum = ecode;
			msg->data[0] = data;
		}
	}
}

int lin_init(lin_bus_t *lin, uart_bus_t *uart, int baud)
{
	int ecode = -1;
	sys_verify(lin != NULL);
	if(lin->uart == NULL) { //1st time init
		memset(lin, 0x00, sizeof(lin_bus_t));
		lin->uart = uart;
		lin->rx_timeout_ms = LIN_RX_TIMEOUT_MS_DEF;
		lin->rx_msg_busy = &lin->rx_msg_fifo[0];
		lin->rx_msg_idle = &lin->rx_msg_fifo[1];
		lin->rx_msg_over = NULL;

		uart_cfg_t cfg = UART_CFG_DEF;
		cfg.baud = baud;
		cfg.lin = 1;
		memcpy(&lin->uart_cfg, &cfg, sizeof(uart_cfg_t));
		INIT_LIST_HEAD(&lin->txq);
		INIT_LIST_HEAD(&lin->rxq);
		INIT_LIST_HEAD(&lin->free);
	}

	//default = all allow
	memset(lin->filter, 0xff, sizeof(lin->filter));
	sys_verify(!uart->init(&lin->uart_cfg));
	sys_verify(!uart->ioctl(UART_IOCTL_ISR_RX, lin_rx_isr));
	sys_verify(!uart->ioctl(UART_IOCTL_PRIV_SET, lin));
	ecode = 0;
error:
	return ecode;
}

//filter is a bitmask of 64 pid
int lin_filt(lin_bus_t *lin, uint8_t *filter)
{
	int ecode = -1;
	sys_verify(lin != NULL);
	memcpy(lin->filter, filter, sizeof(lin->filter));
	ecode = 0;
error:
	return ecode;
}

//add a msg to txq
int lin_send(lin_bus_t *lin, const lin_msg_t *msg)
{
	int ecode = -1;
	lin_mq_t *mq = NULL;
	uart_bus_t *uart = NULL;
	sys_verify(lin != NULL);
	uart = lin->uart;
	sys_verify(uart != NULL);

	if(msg->ovw) {
		mq = mq_search_by_pid(&lin->txq, msg->pid);
		if(mq != NULL) {
			uart->ioctl(UART_IOCTL_IRQ_EN, 0);
			memcpy(&mq->msg, msg, sizeof(lin_msg_t));
			uart->ioctl(UART_IOCTL_IRQ_EN, 1);
		}
	}

	if(mq == NULL) {
		uart->ioctl(UART_IOCTL_IRQ_EN, 0);
		mq = mq_malloc(lin);
		uart->ioctl(UART_IOCTL_IRQ_EN, 1);

		sys_verify(mq != NULL);
		INIT_LIST_HEAD(&mq->list);
		memcpy(&mq->msg, msg, sizeof(lin_msg_t));

		uart->ioctl(UART_IOCTL_IRQ_EN, 0);
		list_add_tail(&mq->list, &lin->txq);
		lin->txq_sz ++;
		uart->ioctl(UART_IOCTL_IRQ_EN, 1);
	}

	ecode = 0;
error:
	return ecode;
}

//fetch a msg from rxq
int lin_recv(lin_bus_t *lin, lin_msg_t *msg)
{
	int ecode = -1;
	lin_mq_t *mq = NULL;
	uart_bus_t *uart = NULL;
	sys_verify(lin != NULL);
	uart = lin->uart;
	sys_verify(uart != NULL);

	sys_verify(!list_empty(&lin->rxq));
	uart->ioctl(UART_IOCTL_IRQ_EN, 0);
	mq = list_first_entry(&lin->rxq, lin_mq_t, list);
	if(msg) memcpy(msg, &mq->msg, sizeof(lin_msg_t));
	mq_free(lin, mq);
	lin->rxq_sz --;
	uart->ioctl(UART_IOCTL_IRQ_EN, 1);
	ecode = 0;
error:
	return ecode;
}

//used by master only
int lin_sync(lin_bus_t *lin, uint8_t pid)
{
	int ecode = -1;
	uart_bus_t *uart = NULL;
	sys_verify(lin != NULL);
	uart = lin->uart;
	sys_verify(uart != NULL);
	sys_verify(!lin_bus_sync(uart, pid));

	ecode = 0;
error:
	return ecode;
}

void lin_flush_tx(lin_bus_t *lin, uint8_t tx_pid)
{
	struct list_head *curr, *next;
	uart_bus_t *uart = NULL;
	sys_verify(lin != NULL);
	uart = lin->uart;
	sys_verify(uart != NULL);

	list_for_each_safe(curr, next, &lin->txq) {
		lin_mq_t *mq = list_entry(curr, lin_mq_t, list);
		if((tx_pid == LIN_PID_ANY) || (tx_pid == mq->msg.pid)) {
			uart->ioctl(UART_IOCTL_IRQ_EN, 0);
			mq_free(lin, mq);
			lin->txq_sz --;
			uart->ioctl(UART_IOCTL_IRQ_EN, 1);
		}
	}

error:
	return;
}

void lin_flush_rx(lin_bus_t *lin, uint8_t rx_pid)
{
	struct list_head *curr, *next;
	uart_bus_t *uart = NULL;
	sys_verify(lin != NULL);
	uart = lin->uart;
	sys_verify(uart != NULL);

	list_for_each_safe(curr, next, &lin->rxq) {
		lin_mq_t *mq = list_entry(curr, lin_mq_t, list);
		if((rx_pid == LIN_PID_ANY) || (rx_pid == mq->msg.pid)) {
			uart->ioctl(UART_IOCTL_IRQ_EN, 0);
			mq_free(lin, mq);
			lin->rxq_sz --;
			uart->ioctl(UART_IOCTL_IRQ_EN, 1);
		}
	}

error:
	return;
}
