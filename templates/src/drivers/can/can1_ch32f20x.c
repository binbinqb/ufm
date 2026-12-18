/*
 * 	miaofng@2021-07-01 initial version
 *  !!!warning!!!: do not use filter of rbuf0 and rbuf1 at the same time, hw has bug???
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "ulp/can.h"
#include <stdarg.h>

#include "ch32f20x_rcc.h"
#include "ch32f20x_can.h"
#include "ch32f20x_misc.h"
#include <string.h>

#define CANx CAN1

//total 28 filter banks
#define CAN2SB 14 //CAN1:0-13, CAN2:14-27
#define NR_OF_FIFO0_BANKS 7
#define NR_OF_FIFO1_BANKS (14-NR_OF_FIFO0_BANKS)

#define RX_FIFO_SZ CONFIG_CAN1_RFSZ
#if RX_FIFO_SZ > 0
static can_msg_t can_fifo_rx[RX_FIFO_SZ];
static int can_fifo_ridx;
static int can_fifo_widx;
#endif

#if CONFIG_CAN_UDS_AA == 1
static can_msg_t can_msg_flow;
#endif

static can_rx_handler_t can_isr_on_rx0;
static can_rx_handler_t can_isr_on_rx1;

static int efilt(int rbuf, const can_filter_t *filter, int n);
static int ioctl(int cmd, ...);
static int send(const can_msg_t *msg);

#if CONFIG_CAN_UDS_AA == 1
static int send_msg_flow(void)
{
	send(&
	
	
	);
	return 0;
}
#endif

#if RX_FIFO_SZ > 0
static void can_isr_fifo_rx(const can_bus_t *can, can_msg_t *msg)
{
	int widx = can_fifo_widx + 1;
	widx -= (widx >= RX_FIFO_SZ) ? RX_FIFO_SZ : 0;
	if(widx != can_fifo_ridx) { //avoid overflow
		memcpy(&can_fifo_rx[can_fifo_widx], msg, sizeof(can_msg_t));
		can_fifo_widx = widx;
	}
}
#endif

static void init(const can_cfg_t *cfg)
{
	CAN_InitTypeDef CAN_InitSturcture={0};
	RCC_APB1PeriphClockCmd( RCC_APB1Periph_CAN1, ENABLE );
	CAN_DeInit(CANx);

	/*baudrate
	although for stm32f1xx 1TQ+3TQ+5TQ=9TQ is better than others
	but for stm32L4xx 1TQ+3TQ+4TQ is more favorable
	because:
	sys_clk@stm32f1xx = 72MHz, both 8TQ or 9TQ has no issue
	sys_clk@stm32l4xx = 80MHz, 9TQ will be a big trouble(80/9 = 8.88888)
	then we could not get baudrate like 100K/250K/500K/1M
	*/
	RCC_ClocksTypeDef clk_list;
	RCC_GetClocksFreq(&clk_list);
	int prediv = clk_list.PCLK1_Frequency / cfg->baud / (1 + 3 + 5); //range: 1-1024

	CAN_InitSturcture.CAN_TTCM = DISABLE;
	CAN_InitSturcture.CAN_ABOM = DISABLE; //auto bus-off
	CAN_InitSturcture.CAN_AWUM = DISABLE; //auto wakeup
	CAN_InitSturcture.CAN_NART = DISABLE;  //auto retransmission
	CAN_InitSturcture.CAN_RFLM = DISABLE; //rx fifo lock mode(lost new when overflow)
	CAN_InitSturcture.CAN_TXFP = ENABLE; //tx fifo priority(0->by can_id, 1->by send order)
	CAN_InitSturcture.CAN_Mode = CAN_Mode_Normal;
	CAN_InitSturcture.CAN_SJW = CAN_SJW_1tq;
	CAN_InitSturcture.CAN_BS1 = CAN_BS2_3tq;
	CAN_InitSturcture.CAN_BS2 = CAN_BS1_5tq;
	CAN_InitSturcture.CAN_Prescaler = prediv;
	CAN_Init(CANx, &CAN_InitSturcture );
	efilt(0, NULL, 1); //rbuf0=rx_all

#if CONFIG_CAN_UDS_AA == 1
	memset(&can_msg_flow, 0x00, sizeof(can_msg_t));
	can_msg_flow.dlc     = 8;
	can_msg_flow.data[0] = 0x30;
#endif

#if RX_FIFO_SZ > 0
	ioctl(CAN_IOCTL_ISR_RX0, can_isr_fifo_rx);
#endif

	ioctl(CAN_IOCTL_FLUSH_TX);
	ioctl(CAN_IOCTL_FLUSH_RX);
}

static int esend(int mailbox, const can_msg_t *msg)
{
	int ecode = -1;
	sys_assert((mailbox >= 0) && (mailbox < 3));

	//auto detect sid or eid & and rtr info inside can_id
	uint32_t cid = msg->id;
	int IDE = (cid & CAN_CID_IDE) ? 1 : msg->ide;
	int RTR = (cid & CAN_CID_RTR) ? 1 : msg->rtr;
	cid &= CAN_MSK_EID;
	IDE = (cid > CAN_MSK_SID) ? 1 : IDE;

	//to do send
	uint32_t TMEx = CAN_TSTATR_TME0 << mailbox; //transmit mailbox empty
	if(CANx->TSTATR & TMEx) {
		uint32_t TXMIR = cid << (IDE ? 3 : 21);
		TXMIR |= IDE ? (1 << 2) : 0;
		TXMIR |= RTR ? (1 << 1) : 0;
		CANx->sTxMailBox[mailbox].TXMIR = TXMIR;

		CANx->sTxMailBox[mailbox].TXMDTR &= ( uint32_t )0xFFFFFFF0;
		CANx->sTxMailBox[mailbox].TXMDTR |= msg->dlc;

		CANx->sTxMailBox[mailbox].TXMDHR = (
			((uint32_t)msg->data[7] << 24) |
			((uint32_t)msg->data[6] << 16) |
			((uint32_t)msg->data[5] <<  8) |
			((uint32_t)msg->data[4] <<  0)
		);

		CANx->sTxMailBox[mailbox].TXMDLR = (
			((uint32_t)msg->data[3] << 24) |
			((uint32_t)msg->data[2] << 16) |
			((uint32_t)msg->data[1] <<  8) |
			((uint32_t)msg->data[0] <<  0)
		);

		CANx->sTxMailBox[mailbox].TXMIR |= 0x01; //TXRQ
		ecode = 0;
	}

	return ecode;
}

static int erecv(int rbuf, can_msg_t *msg)
{
	int ecode = -1;
	sys_assert((rbuf >= 0) && (rbuf < 2));

	int npending = (rbuf ? CANx->RFIFO1 : CANx->RFIFO0) & 0x03;
	if(npending) {
		if(msg != NULL) {
			uint32_t RXMIR = CANx->sFIFOMailBox[rbuf].RXMIR;
			msg->ide = (RXMIR & (1 << 2)) ? 1 : 0;
			msg->rtr = (RXMIR & (1 << 1)) ? 1 : 0;
			msg->id  = RXMIR >> (msg->ide ? 3 : 21);

			uint32_t RXMDTR = CANx->sFIFOMailBox[rbuf].RXMDTR;
			msg->dlc = RXMDTR & 0x0F;

			uint32_t rxdl = CANx->sFIFOMailBox[rbuf].RXMDLR;
			uint32_t rxdh = CANx->sFIFOMailBox[rbuf].RXMDHR;
			msg->data[0] = (uint8_t)((rxdl >>  0) & 0xFF);
			msg->data[1] = (uint8_t)((rxdl >>  8) & 0xFF);
			msg->data[2] = (uint8_t)((rxdl >> 16) & 0xFF);
			msg->data[3] = (uint8_t)((rxdl >> 24) & 0xFF);
			msg->data[4] = (uint8_t)((rxdh >>  0) & 0xFF);
			msg->data[5] = (uint8_t)((rxdh >>  8) & 0xFF);
			msg->data[6] = (uint8_t)((rxdh >> 16) & 0xFF);
			msg->data[7] = (uint8_t)((rxdh >> 24) & 0xFF);
		}

		//release the mailbox @FIFOx(each rxfifo has 3 mailbox)
		if(rbuf) CANx->RFIFO1 |= CAN_RFIFO1_RFOM1;
		else CANx->RFIFO0 |= CAN_RFIFO0_RFOM0;
		ecode = 0;
	}

	//for fast uds flow-ctrl aa process
#if CONFIG_CAN_UDS_AA == 1
	if(!ecode && can_msg_flow.id) {
		/*
		0x00(0000xxxx) single frame
		0x10(0001xxxx) first frame
		0x20(0010xxxx) consecutive frame
		0x30(0011xxxx) flow control
		TX 0x18DA21FA 03 22 F1 8C 00 00 00 00
		RX 0x18DAFA21 10 13 62 F1 8C 00 00 00 <----- 0x10 means first frame
		TX 0x18DA21FA 30 00 00 00 00 00 00 00
		RX 0x18DAFA21 21 00 00 00 00 00 00 00
		RX 0x18DAFA21 22 00 00 33 02 03 04 00
		*/
		if((msg->data[0] & 0xF0) == 0x10) {
			//send(&can_msg_flow);
			sys_alarm(10, send_msg_flow);
		}
	}
#endif
	return ecode;
}

/* stm32 has enough filter banks, to make the api as simple as possible:
- id_list mode will not supported
- default both sid and eid are allowed(use CAN_MASK_IDE if u want only one of them)
- CAN1.rbuf0=0..6, CAN1.rbuf1=7..13, CAN2.rbuf0=14..20, CAN2.rbuf1=21..27
- even with 16bit id&msk, 32bit match mode is used
- only CAN1 has filter related register!!!(stm32 hw limited)
*/

static int efilt(int rbuf, const can_filter_t *filter, int n)
{
	sys_assert(n <= (rbuf ? NR_OF_FIFO1_BANKS : NR_OF_FIFO0_BANKS));
	const can_filter_t filter_rx_all = {.msk = 0};
	if((filter == NULL) && (n == 1)) {
		filter = &filter_rx_all;
	}

	int bank_shift = 0;
	int bank_start = bank_shift + ((rbuf == 0) ? 0 : NR_OF_FIFO0_BANKS);
	uint32_t msk_rbuf0 = ((1 << NR_OF_FIFO0_BANKS) - 1) << (bank_shift + 0);
	uint32_t msk_rbuf1 = ((1 << NR_OF_FIFO1_BANKS) - 1) << (bank_shift + NR_OF_FIFO0_BANKS);
	uint32_t msk_rbufx = (rbuf == 0) ? msk_rbuf0 : msk_rbuf1;

	CAN1->FCTLR   |= 0x01; //FINIT
	CAN1->FAFIFOR |= msk_rbuf1;
	CAN1->FWR     &= ~ msk_rbufx; //de-active filters @current rx fifo

	for(int i = 0; i < n; i ++) {
		int bank = bank_start + i;

		//only use 32bit id&mask mode
		CAN1->FSCFGR |=  (1 << bank); //1->single 32bit mode
		CAN1->FMCFGR &= ~(1 << bank); //1->id list mode

		int cid = filter[i].cid & CAN_MSK_EID;
		int msk = filter[i].msk & CAN_MSK_EID;

		//id is 29bit?
		int IDE = filter[i].cid & CAN_CID_IDE;
		if(!IDE) { //auto identify
			IDE |= cid > CAN_MSK_SID;
			IDE |= msk > CAN_MSK_SID;
		}

		//STID[10:3], STID[2:0]|EXID[17:13]; EXID[12:5], EXID[4:0]|IDE|RTR|0
		//STID[10:3], STID[2:0] ..................................|IDE|RTR|0
		uint32_t fr1 = IDE ? (cid << 3) : (cid << (3 + 18));
		uint32_t fr2 = IDE ? (msk << 3) : (msk << (3 + 18));

		fr1 |= IDE ? (1 << 2) : 0; //note: extend frame IDE=1
		fr1 |= (filter[i].cid & CAN_CID_RTR) ? (1 << 1) : 0;

		fr2 |= (filter[i].msk & CAN_MSK_IDE) ? (1 << 2) : 0;
		fr2 |= (filter[i].msk & CAN_MSK_RTR) ? (1 << 1) : 0;

		CAN1->sFilterRegister[bank].FR1 = fr1;
		CAN1->sFilterRegister[bank].FR2 = fr2;
		CAN1->FWR |= 1 << bank; //activate this bank
	}

#if defined (CH32F20x_D6)
	{
		for(int i = 0; i < 64; i++){
			*(__IO uint16_t *)(0x40006000 + 512 + 4 * i) = *(__IO uint16_t *)(0x40006000 + 768 + 4 * i);
			*(uint16_t *)(0x40006000 + 768 + 4 * i) = 0;
		}
	}
#endif
	CAN1->FCTLR &= ~0x01; //FINIT
	return 0;
}

static int filt(const can_filter_t *filter, int n)
{
	return efilt(0, filter, n);
}

static int send(const can_msg_t *msg)
{
#if CONFIG_CAN_UDS_AA == 1
	if(msg->uds) {
		if(can_msg_flow.id) {
			if((msg->data[0] == 0x30) && (msg->aaf == 0)) {
				//already been sent by uds aa function
				return 0;
			}
		}
		else {
			//enter into uds work mode
			can_msg_flow.id   = msg->id;
			can_msg_flow.uds  = 1;
			can_msg_flow.aaf  = 1;
		}
	}
	else {
		//exit uds mode
		can_msg_flow.id = 0;
	}
#endif

	int not_been_sent, ecode = -1;
	for(int mailbox = 0; mailbox < 3; mailbox ++) {
		CANx->INTENR &= ~CAN_IT_FMP0;
		not_been_sent = esend(mailbox, msg);
		CANx->INTENR |= CAN_IT_FMP0;
		if(!not_been_sent) {
			ecode = 0;
			break;
		}
	}
	return ecode;
}

static int recv(can_msg_t *msg)
{
	int ecode = -1;
#if RX_FIFO_SZ > 0
	//try to recv from fifo
	if(can_fifo_ridx != can_fifo_widx) {
		CANx->INTENR &= ~CAN_IT_FMP0;
		memcpy(msg, &can_fifo_rx[can_fifo_ridx], sizeof(can_msg_t));
		int ridx = can_fifo_ridx + 1;
		ridx -= (ridx >= RX_FIFO_SZ) ? RX_FIFO_SZ : 0;
		can_fifo_ridx = ridx;
		CANx->INTENR |= CAN_IT_FMP0;
		ecode = 0;
	}
#else
	for(int rbuf = 0; rbuf < 2; rbuf ++) {
		if(!erecv(rbuf, msg)) {
			ecode = 0;
			break;
		}
	}
#endif
	return ecode;
}

#define TBUF_ALL -1
#define RBUF_ALL -1

static void flush_tx(int tbuf)
{
	for(int mailbox = 0; mailbox < 3; mailbox ++) {
		if((mailbox == tbuf)||(tbuf == TBUF_ALL)) {
			CANx->TSTATR |= (mailbox == 0) ? (1 <<  7) : 0; //ABRQ0
			CANx->TSTATR |= (mailbox == 1) ? (1 << 15) : 0; //ABRQ1
			CANx->TSTATR |= (mailbox == 2) ? (1 << 23) : 0; //ABRQ2
		}
	}
}

static void flush_rx(int rbuf)
{
	CANx->INTENR &= ~CAN_IT_FMP0;
	if((rbuf == 0) || (rbuf == RBUF_ALL)) {
		CANx->RFIFO0 |= CAN_RFIFO0_RFOM0;
	}

	if((rbuf == 1) || (rbuf == RBUF_ALL)) {
		CANx->RFIFO1 |= CAN_RFIFO1_RFOM1;
	}

#if RX_FIFO_SZ > 0
	can_fifo_ridx = 0;
	can_fifo_widx = 0;
#endif
	CANx->INTENR |= CAN_IT_FMP0;
}

static int ioctl(int cmd, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, cmd);

	switch(cmd) {
	case CAN_IOCTL_FLUSH_TX0:
	case CAN_IOCTL_FLUSH_TX1:
	case CAN_IOCTL_FLUSH_TX2:
		{
			int mailbox = cmd - CAN_IOCTL_FLUSH_TX0;
			flush_tx(mailbox);
		}
		break;
	case CAN_IOCTL_FLUSH_TX:
		flush_tx(-1);
		break;

	case CAN_IOCTL_FLUSH_RX:
		flush_rx(-1);
		break;

	case CAN_IOCTL_TX0:
	case CAN_IOCTL_TX1:
	case CAN_IOCTL_TX2:
		{
			int mailbox = cmd - CAN_IOCTL_TX0;
			const can_msg_t *msg = va_arg(args, const can_msg_t *);
			sys_verify(!esend(mailbox, msg));
		}
		break;

	case CAN_IOCTL_RX0:
	case CAN_IOCTL_RX1:
		{
			int mailbox = cmd - CAN_IOCTL_RX0;
			can_msg_t *msg = va_arg(args, can_msg_t *);
			sys_verify(!erecv(mailbox, msg));
		}
		break;

	case CAN_IOCTL_FILT_RX0:
	case CAN_IOCTL_FILT_RX1:
		{
			int mailbox = cmd - CAN_IOCTL_FILT_RX0;
			const can_filter_t *filter = va_arg(args, const can_filter_t*);
			int n = va_arg(args, int);
			sys_verify(efilt(mailbox, filter, n));
		}
		break;

	case CAN_IOCTL_ISR_RX0:
		{
			CANx->INTENR &= ~CAN_IT_FMP0;
			can_isr_on_rx0 = va_arg(args, can_rx_handler_t);
			if(can_isr_on_rx0) {
				CANx->INTENR |= CAN_IT_FMP0;
				NVIC_InitTypeDef NVIC_InitStructure = {0};
				NVIC_InitStructure.NVIC_IRQChannel = USB_LP_CAN1_RX0_IRQn;
				NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_DEF;
				NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_DEF;
				NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
				NVIC_Init(&NVIC_InitStructure);
				//NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);
			}
			else {
				NVIC_DisableIRQ(USB_LP_CAN1_RX0_IRQn);
			}
		}
		break;
	case CAN_IOCTL_ISR_RX1:
		{
			CANx->INTENR &= ~CAN_IT_FMP1;
			can_isr_on_rx1 = va_arg(args, can_rx_handler_t);
			if(can_isr_on_rx1) {
				CANx->INTENR |= CAN_IT_FMP1;
				NVIC_InitTypeDef NVIC_InitStructure = {0};
				NVIC_InitStructure.NVIC_IRQChannel = CAN1_RX1_IRQn;
				NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_DEF;
				NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_DEF;
				NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
				NVIC_Init(&NVIC_InitStructure);
				//NVIC_EnableIRQ(CAN1_RX1_IRQn);
			}
			else {
				NVIC_DisableIRQ(CAN1_RX1_IRQn);
			}
		}
		break;

	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	va_end(args);
	return ecode;
}

const can_bus_t can1 = {
	.init = init,
	.send = send,
	.recv = recv,
	.filt = filt,
	.ioctl = ioctl,
	.regs = CANx,
};

void USB_LP_CAN1_RX0_IRQHandler(void)
{
	if(can_isr_on_rx0) {
		can_msg_t msg;
		while(!erecv(0, &msg)) {
			can_isr_on_rx0(&can1, &msg);
		}
	}
}

void CAN1_RX1_IRQHandler(void)
{
	if(can_isr_on_rx1) {
		can_msg_t msg;
		while(!erecv(1, &msg)) {
			can_isr_on_rx1(&can1, &msg);
		}
	}
}
