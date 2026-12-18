/*
 * 	miaofng@2021-07-01 initial version
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "ulp/can.h"
#include <stdarg.h>

#if CONFIG_CPU_STM32F10X == 1
#include "stm32f1xx.h"
#include "stm32f1xx_hal_can.h"
#endif

#if CONFIG_CPU_STM32L4XX == 1
#include "stm32l4xx.h"
#include "stm32l4xx_hal_can.h"
#endif

#define CANx CAN2

//can2 filter start bank
#define CAN2SB 14 //CAN1:0-13, CAN2:14-27

#define TBUF_ALL -1
#define RBUF_ALL -1

can_rx_handler_t can_isr_on_rx0;
can_rx_handler_t can_isr_on_rx1;

static int efilt(int rfifo, const can_filter_t *filter, int n);

static void init(const can_cfg_t *cfg)
{
	__HAL_RCC_CAN2_CLK_ENABLE();

	//reset, then enter into init mode
	CANx->MCR |= CAN_MCR_RESET;
	CANx->MCR &= ~CAN_MCR_SLEEP;
	CANx->MCR |= CAN_MCR_INRQ;
	time_t deadline = time_get(10);
	while((CANx->MSR & CAN_MSR_INAK) == 0) {
		sys_assert(time_left(deadline) > 0);
	}

	/*baudrate
	although for stm32f1xx 1TQ+3TQ+5TQ=9TQ is better than others
	but for stm32L4xx 1TQ+3TQ+4TQ is more favorable
	because:
	sys_clk@stm32f1xx = 72MHz, both 8TQ or 9TQ has no issue
	sys_clk@stm32l4xx = 80MHz, 9TQ will be a big trouble(80/9 = 8.88888)
	then we could not get baudrate like 100K/250K/500K/1M
	*/
	uint32_t regv = CAN_SJW_1TQ | CAN_BS1_3TQ | CAN_BS2_4TQ;
	regv |= cfg->silent   ? CAN_BTR_SILM : 0;
	regv |= cfg->loopback ? CAN_BTR_LBKM : 0;
	uint32_t pclk = HAL_RCC_GetPCLK1Freq();
	regv |= (pclk / cfg->baud / (1+3+4) - 1);
	CANx->BTR = regv;

	//filter bank between CAN1&CAN2
#if (STM32F105xC == 1) || (STM32F107xC == 1)
	CAN1->FMR = (CAN2SB << 8) | 0; //note: FINIT is 0 here
#endif

	//go to normal mode
	regv = 0; //CAN_MCR_INRQ;
	regv |= CAN_MCR_ABOM;
	regv |= CAN_MCR_AWUM;
	regv |= CAN_MCR_TXFP; //enable tx fifo like priority mode
	CANx->MCR = regv;
	deadline = time_get(10);
	while(CANx->MSR & CAN_MSR_INAK) {
		sys_assert(time_left(deadline) > 0);
	}

	efilt(0, NULL, 1); //rfifo1 = rx all
}

static int esend(int mailbox, const can_msg_t *msg)
{
	int ecode = -1;
	sys_assert((mailbox >= 0) && (mailbox < 3));
	uint32_t TMEx = CAN_TSR_TME0 << mailbox; //transmit mailbox empty
	if(CANx->TSR & TMEx) {
		//auto detect sid or eid & and rtr info inside can_id
		uint32_t cid = msg->id;
		int IDE = (cid & CAN_CID_IDE) ? 1 : msg->ide;
		int RTR = (cid & CAN_CID_RTR) ? 1 : msg->rtr;
		cid &= CAN_MSK_EID;
		IDE = (cid > CAN_MSK_SID) ? 1 : IDE;

		uint32_t tir = IDE ? (cid << CAN_TI0R_EXID_Pos) : (cid << CAN_TI0R_STID_Pos);
		tir |= IDE ? CAN_TI0R_IDE : 0;
		tir |= RTR ? CAN_TI0R_RTR : 0;
		CANx->sTxMailBox[mailbox].TIR = tir;
		CANx->sTxMailBox[mailbox].TDTR = msg->dlc;
		CANx->sTxMailBox[mailbox].TDHR = (
			((uint32_t)msg->data[7] << CAN_TDH0R_DATA7_Pos) |
			((uint32_t)msg->data[6] << CAN_TDH0R_DATA6_Pos) |
			((uint32_t)msg->data[5] << CAN_TDH0R_DATA5_Pos) |
			((uint32_t)msg->data[4] << CAN_TDH0R_DATA4_Pos)
		);
		CANx->sTxMailBox[mailbox].TDLR = (
			((uint32_t)msg->data[3] << CAN_TDL0R_DATA3_Pos) |
			((uint32_t)msg->data[2] << CAN_TDL0R_DATA2_Pos) |
			((uint32_t)msg->data[1] << CAN_TDL0R_DATA1_Pos) |
			((uint32_t)msg->data[0] << CAN_TDL0R_DATA0_Pos)
		);

		//request to send now ..
		CANx->sTxMailBox[mailbox].TIR |= CAN_TI0R_TXRQ;
		ecode = 0;
	}
	return ecode;
}

static int erecv(int rfifo, can_msg_t *msg)
{
	int ecode = -1;
	sys_assert((rfifo >= 0) && (rfifo < 2));

	int npending = (rfifo ? CANx->RF1R : CANx->RF0R) & 0x03;
	if(npending) {
		if(msg != NULL) {
			uint32_t rir = CANx->sFIFOMailBox[rfifo].RIR;
			msg->ide = rir & CAN_RI0R_IDE ? 1 : 0;
			msg->rtr = rir & CAN_RI0R_RTR ? 1 : 0;
			msg->id  = rir >> (msg->ide ? CAN_RI0R_EXID_Pos : CAN_TI0R_STID_Pos);
			msg->dlc = CANx->sFIFOMailBox[rfifo].RDTR & 0x0F;

			uint32_t rdlr = CANx->sFIFOMailBox[rfifo].RDLR;
			uint32_t rdhr = CANx->sFIFOMailBox[rfifo].RDHR;
			msg->data[0] = (uint8_t)((CAN_RDL0R_DATA0 & rdlr) >> CAN_RDL0R_DATA0_Pos);
			msg->data[1] = (uint8_t)((CAN_RDL0R_DATA1 & rdlr) >> CAN_RDL0R_DATA1_Pos);
			msg->data[2] = (uint8_t)((CAN_RDL0R_DATA2 & rdlr) >> CAN_RDL0R_DATA2_Pos);
			msg->data[3] = (uint8_t)((CAN_RDL0R_DATA3 & rdlr) >> CAN_RDL0R_DATA3_Pos);
			msg->data[4] = (uint8_t)((CAN_RDH0R_DATA4 & rdhr) >> CAN_RDH0R_DATA4_Pos);
			msg->data[5] = (uint8_t)((CAN_RDH0R_DATA5 & rdhr) >> CAN_RDH0R_DATA5_Pos);
			msg->data[6] = (uint8_t)((CAN_RDH0R_DATA6 & rdhr) >> CAN_RDH0R_DATA6_Pos);
			msg->data[7] = (uint8_t)((CAN_RDH0R_DATA7 & rdhr) >> CAN_RDH0R_DATA7_Pos);
		}

		//release the mailbox @FIFOx(each rxfifo has 3 mailbox)
		CANx->RF0R |= (rfifo == 0) ? CAN_RF0R_RFOM0 : 0;
		CANx->RF1R |= (rfifo == 1) ? CAN_RF1R_RFOM1 : 0;
		ecode = 0;
	}
	return ecode;
}

/* stm32 has enough filter banks, to make the api as simple as possible:
- id_list mode will not supported
- default both sid and eid are allowed(use CAN_MASK_IDE if u want only one of them)
- CAN1.rfifo0=0..6, CAN1.rfifo1=7..13, CAN2.rfifo0=14..20, CAN2.rfifo1=21..27
- even with 16bit id&msk, 32bit match mode is used
- only CAN1 has filter related register!!!(stm32 hw limited)
*/

#define NR_OF_FIFO0_BANKS 7
#define NR_OF_FIFO1_BANKS (14-NR_OF_FIFO0_BANKS)

static int efilt(int rfifo, const can_filter_t *filter, int n)
{
	sys_assert(n <= rfifo ? NR_OF_FIFO1_BANKS : NR_OF_FIFO0_BANKS);
	const can_filter_t filter_rx_all = {.msk = 0};
	if((filter == NULL) || (n == 0)) {
		filter = &filter_rx_all;
		n      = 1;
	}

	CAN1->FMR |= CAN_FMR_FINIT;

	int bank_shift = CAN2SB;
	int bank_start = bank_shift + ((rfifo == 0) ? 0 : NR_OF_FIFO0_BANKS);
	uint32_t msk_rfifo0 = ((1 << NR_OF_FIFO0_BANKS) - 1) << (bank_shift + 0);
	uint32_t msk_rfifo1 = ((1 << NR_OF_FIFO1_BANKS) - 1) << (bank_shift + NR_OF_FIFO0_BANKS);
	uint32_t msk_rfifox = (rfifo == 0) ? msk_rfifo0 : msk_rfifo1;

	CAN1->FFA1R |= msk_rfifo1;
	CAN1->FA1R &= ~ msk_rfifox; //de-active filters @current rx fifo

	for(int i = 0; i < n; i ++) {
		int bank = bank_start + i;

		//only use 32bit id&mask mode
		CAN1->FS1R |=  (1 << bank);
		CAN1->FM1R &= ~(1 << bank);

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
		CAN1->FA1R |= 1 << bank; //activate this bank
	}

	CAN1->FMR &= ~CAN_FMR_FINIT;
	return 0;
}

static int filt(const can_filter_t *filter, int n)
{
	return efilt(0, filter, n);
}

static int send(const can_msg_t *msg)
{
	int ecode = -1;
	for(int mailbox = 0; mailbox < 3; mailbox ++) {
		if(!esend(mailbox, msg)) {
			ecode = 0;
			break;
		}
	}
	return ecode;
}

static int recv(can_msg_t *msg)
{
	int ecode = -1;
	for(int rfifo = 0; rfifo < 2; rfifo ++) {
		if(!erecv(rfifo, msg)) {
			ecode = 0;
			break;
		}
	}
	return ecode;
}

void flush_tx(int tbuf)
{
	for(int mailbox = 0; mailbox < 3; mailbox ++) {
		if((mailbox == tbuf)||(tbuf == TBUF_ALL)) {
			CANx->TSR |= (mailbox == 0) ? CAN_TSR_ABRQ0 : 0;
			CANx->TSR |= (mailbox == 1) ? CAN_TSR_ABRQ1 : 0;
			CANx->TSR |= (mailbox == 2) ? CAN_TSR_ABRQ2 : 0;
		}
	}
}

void flush_rx(int rbuf)
{
	for(int rfifo = 0; rfifo < 2; rfifo ++) {
		if((rfifo == rbuf)||(rbuf == RBUF_ALL)) {
			erecv(rfifo, NULL);
		}
	}
}

int ioctl(int cmd, ...)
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
			CANx->IER &= ~CAN_IER_FMPIE0;
			can_isr_on_rx0 = va_arg(args, can_rx_handler_t);
			if(can_isr_on_rx0) {
				CANx->IER |= CAN_IER_FMPIE0;
				NVIC_EnableIRQ(CAN2_RX0_IRQn);
			}
			else {
				NVIC_DisableIRQ(CAN2_RX0_IRQn);
			}
		}
		break;
	case CAN_IOCTL_ISR_RX1:
		{
			CANx->IER &= ~CAN_IER_FMPIE1;
			can_isr_on_rx1 = va_arg(args, can_rx_handler_t);
			if(can_isr_on_rx1) {
				CANx->IER |= CAN_IER_FMPIE1;
				NVIC_EnableIRQ(CAN2_RX1_IRQn);
			}
			else {
				NVIC_DisableIRQ(CAN2_RX1_IRQn);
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

const can_bus_t can2 = {
	.init = init,
	.send = send,
	.recv = recv,
	.filt = filt,
	.ioctl = ioctl,
	.regs = CANx,
};

void CAN2_RX0_IRQHandler(void)
{
	if(can_isr_on_rx0) {
		can_msg_t msg;
		while(!erecv(0, &msg)) {
			can_isr_on_rx0(&can2, &msg);
		}
	}
}

void CAN2_RX1_IRQHandler(void)
{
	if(can_isr_on_rx1) {
		can_msg_t msg;
		while(!erecv(1, &msg)) {
			can_isr_on_rx1(&can2, &msg);
		}
	}
}
