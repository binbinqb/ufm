/*
 * 	miaofng@2023-04-02 initial version
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "ulp/can.h"
#include <stdarg.h>

#include "stm32g0xx_hal.h"
#include <string.h>

#define CANx FDCAN1
static FDCAN_HandleTypeDef hfdcanx;

#define RX_FIFO_SZ CONFIG_CAN1_RFSZ
#if RX_FIFO_SZ > 0
static can_msg_t can_fifo_rx[RX_FIFO_SZ];
static int can_fifo_ridx;
static int can_fifo_widx;
#endif

#if CONFIG_CAN_UDS_AA == 1
static can_msg_t can_msg_flow;
#endif

can_rx_handler_t can_isr_on_rx0;
//can_rx_handler_t can_isr_on_rx1;

static int filt(const can_filter_t *filter, int n);
static int ioctl(int cmd, ...);
static int send(const can_msg_t *msg);

#if CONFIG_CAN_UDS_AA == 1
static int send_msg_flow(void)
{
	send(&can_msg_flow);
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
	uint32_t fpclk, prediv;
	RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};
	PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_FDCAN;
	PeriphClkInit.FdcanClockSelection = RCC_FDCANCLKSOURCE_PCLK1;
	sys_assert(HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) == HAL_OK);
	__HAL_RCC_FDCAN_CLK_ENABLE();

	/*baudrate
	although for stm32f1xx 1TQ+3TQ+5TQ=9TQ is better than others
	but for stm32L4xx 1TQ+3TQ+4TQ is more favorable
	because:
	sys_clk@stm32f1xx = 72MHz, both 8TQ or 9TQ has no issue
	sys_clk@stm32l4xx = 80MHz, 9TQ will be a big trouble(80/9 = 8.88888)
	then we could not get baudrate like 100K/250K/500K/1M
	sys_clk@stm32g0xx = 64MHz
	*/
	fpclk  = HAL_RCC_GetPCLK1Freq(); //default = PCLK@RCC_CCIPR2.fdcansel=0b00
	prediv = fpclk / cfg->baud / (1 + 3 + 4); //range: 1-1024

	hfdcanx.Instance = CANx;
	hfdcanx.Init.ClockDivider = FDCAN_CLOCK_DIV1;
	hfdcanx.Init.FrameFormat = FDCAN_FRAME_FD_BRS; //FDCAN_FRAME_CLASSIC
	hfdcanx.Init.Mode = FDCAN_MODE_NORMAL;//FDCAN_MODE_INTERNAL_LOOPBACK; //;
	hfdcanx.Init.AutoRetransmission = ENABLE;
	hfdcanx.Init.TransmitPause = ENABLE;
	hfdcanx.Init.ProtocolException = DISABLE;
	hfdcanx.Init.NominalPrescaler = prediv; //[1,512), 1@8Mbps
	hfdcanx.Init.NominalSyncJumpWidth = 1;
	hfdcanx.Init.NominalTimeSeg1 = 3;
	hfdcanx.Init.NominalTimeSeg2 = 4;
	hfdcanx.Init.DataPrescaler = 2; //2@4Mbps(max=5Mbps@COS1042T/3)
	hfdcanx.Init.DataSyncJumpWidth = 1;
	hfdcanx.Init.DataTimeSeg1 = 3;
	hfdcanx.Init.DataTimeSeg2 = 4;
	hfdcanx.Init.StdFiltersNbr = 0; //[0, 28)
	hfdcanx.Init.ExtFiltersNbr = 0; //[0, 8)
	hfdcanx.Init.TxFifoQueueMode = FDCAN_TX_FIFO_OPERATION;
	sys_assert(HAL_FDCAN_Init(&hfdcanx) == HAL_OK);
	filt(NULL, 1); //rbuf0=rx_all

#if CONFIG_CAN_UDS_AA == 1
	memset(&can_msg_flow, 0x00, sizeof(can_msg_t));
	can_msg_flow.dlc     = 8;
	can_msg_flow.data[0] = 0x30;
	ioctl(CAN_IOCTL_ISR_RX0, can_isr_fifo_rx);
#endif

	ioctl(CAN_IOCTL_FLUSH_TX);
	ioctl(CAN_IOCTL_FLUSH_RX);

	//may fail in case already started inside filt()
	HAL_FDCAN_Start(&hfdcanx);
}

static int erecv(int rbuf, can_msg_t *msg)
{
	int ecode = -1;
	FDCAN_RxHeaderTypeDef RxHeader;

	sys_verify(!HAL_FDCAN_GetRxMessage(
		&hfdcanx,
		rbuf ? FDCAN_RX_FIFO1 : FDCAN_RX_FIFO0,
		&RxHeader,
		msg->data
	));

	sys_assert(RxHeader.FDFormat == FDCAN_FRAME_CLASSIC);
	msg->id  = RxHeader.Identifier;
	msg->ide = (RxHeader.IdType == FDCAN_EXTENDED_ID) ? 1 : 0;
	msg->rtr = (RxHeader.RxFrameType == FDCAN_REMOTE_FRAME) ? 1 : 0;
	msg->dlc = (RxHeader.DataLength >> 16) & 0x0F;

	//for fast uds flow-ctrl aa process
#if CONFIG_CAN_UDS_AA == 1
	if(can_msg_flow.id) {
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

	ecode = 0;
error:
	return ecode;
}

/*note: only support FIFO0! how to configure FIFO1?*/
static int filt(const can_filter_t *filter, int n)
{
	int ecode = -1;
	int idx_std = 0;
	int idx_ext = 0;

	static const can_filter_t filter_rx_all = {.msk = 0};
	if((filter == NULL) && (n == 1)) {
		filter = &filter_rx_all;
	}

	HAL_FDCAN_Stop(&hfdcanx);
	for(int i = 0; i < n; i ++) {
		int cid = filter[i].cid & CAN_MSK_EID;
		int msk = filter[i].msk & CAN_MSK_EID;

		//id is 29bit?
		int IDE = filter[i].cid & CAN_CID_IDE;
		if(!IDE) { //auto identify
			IDE |= cid > CAN_MSK_SID;
			IDE |= msk > CAN_MSK_SID;
		}

		FDCAN_FilterTypeDef sFilterConfig;
		sFilterConfig.IdType = IDE ? FDCAN_EXTENDED_ID : FDCAN_STANDARD_ID;
		sFilterConfig.FilterIndex = IDE ? idx_ext : idx_std;
		sFilterConfig.FilterType = FDCAN_FILTER_MASK;
		sFilterConfig.FilterConfig = FDCAN_FILTER_TO_RXFIFO0; //FIFO1 ???
		sFilterConfig.FilterID1 = cid;
		sFilterConfig.FilterID2 = msk;
		sys_verify(!HAL_FDCAN_ConfigFilter(&hfdcanx, &sFilterConfig));

		idx_std += IDE ? 0 : 1;
		idx_ext += IDE ? 1 : 0;
	}

	MODIFY_REG(CANx->RXGFC, FDCAN_RXGFC_LSS, idx_std << 16);
	MODIFY_REG(CANx->RXGFC, FDCAN_RXGFC_LSE, idx_ext << 24);

	sys_verify(!HAL_FDCAN_ConfigGlobalFilter(
		&hfdcanx,
		FDCAN_REJECT, //std - not match
		FDCAN_REJECT, //ext - not match
		FDCAN_FILTER_REMOTE, //std - remote
		FDCAN_FILTER_REMOTE  //ext - remote
	));

	sys_verify(!HAL_FDCAN_Start(&hfdcanx));
	ecode = 0;
error:
	return ecode;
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

	//auto detect sid or eid & and rtr info inside can_id
	int ecode = -1;
	uint32_t cid = msg->id;
	int IDE = (cid & CAN_CID_IDE) ? 1 : msg->ide;
	int RTR = (cid & CAN_CID_RTR) ? 1 : msg->rtr;
	cid &= CAN_MSK_EID;
	IDE = (cid > CAN_MSK_SID) ? 1 : IDE;

	FDCAN_TxHeaderTypeDef TxHeader;
	uint32_t FDCAN_DLC_BYTES_XX = msg->dlc << 16;
	if(msg->dlc > 8) {
		switch(msg->dlc) {
		case 12: FDCAN_DLC_BYTES_XX = FDCAN_DLC_BYTES_12; break;
		case 16: FDCAN_DLC_BYTES_XX = FDCAN_DLC_BYTES_16; break;
		case 20: FDCAN_DLC_BYTES_XX = FDCAN_DLC_BYTES_20; break;
		case 24: FDCAN_DLC_BYTES_XX = FDCAN_DLC_BYTES_24; break;
		case 32: FDCAN_DLC_BYTES_XX = FDCAN_DLC_BYTES_32; break;
		case 48: FDCAN_DLC_BYTES_XX = FDCAN_DLC_BYTES_48; break;
		case 64: FDCAN_DLC_BYTES_XX = FDCAN_DLC_BYTES_64; break;
		default: sys_assert(1 == 0);
		}
	}

	TxHeader.Identifier = msg->id;
	TxHeader.IdType = IDE ? FDCAN_EXTENDED_ID : FDCAN_STANDARD_ID;
	TxHeader.TxFrameType = RTR ? FDCAN_REMOTE_FRAME : FDCAN_DATA_FRAME;
	TxHeader.DataLength = FDCAN_DLC_BYTES_XX;
	TxHeader.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
	TxHeader.BitRateSwitch = FDCAN_BRS_OFF;
	TxHeader.FDFormat = FDCAN_CLASSIC_CAN;
	TxHeader.TxEventFifoControl = FDCAN_NO_TX_EVENTS;
	TxHeader.MessageMarker = 0;
	sys_verify(!HAL_FDCAN_AddMessageToTxFifoQ(
		&hfdcanx,
		&TxHeader,
		(uint8_t *) msg->data
	));

	ecode = 0;
error:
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

void flush_tx(int tbuf)
{
	for(int mailbox = 0; mailbox < 3; mailbox ++) {
		if((mailbox == tbuf)||(tbuf == TBUF_ALL)) {
			if(mailbox == 0) HAL_FDCAN_AbortTxRequest(&hfdcanx, FDCAN_TX_BUFFER0);
			if(mailbox == 1) HAL_FDCAN_AbortTxRequest(&hfdcanx, FDCAN_TX_BUFFER1);
			if(mailbox == 2) HAL_FDCAN_AbortTxRequest(&hfdcanx, FDCAN_TX_BUFFER2);
		}
	}
}

void flush_rx(int rbuf)
{
	CANx->IE &= ~FDCAN_IE_RF0NE;
	if((rbuf == 0) || (rbuf == RBUF_ALL)) {
		//CANx->RFIFO0 |= CAN_RFIFO0_RFOM0;
	}

	if((rbuf == 1) || (rbuf == RBUF_ALL)) {
		//CANx->RFIFO1 |= CAN_RFIFO1_RFOM1;
	}

#if RX_FIFO_SZ > 0
	can_fifo_ridx = 0;
	can_fifo_widx = 0;
#endif
	CANx->IE |= FDCAN_IE_RF0NE;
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

	case CAN_IOCTL_RX0:
	case CAN_IOCTL_RX1:
		{
			int mailbox = cmd - CAN_IOCTL_RX0;
			can_msg_t *msg = va_arg(args, can_msg_t *);
			sys_verify(!erecv(mailbox, msg));
		}
		break;

	case CAN_IOCTL_FILT_RX0:
		{
			const can_filter_t *filter = va_arg(args, const can_filter_t*);
			int n = va_arg(args, int);
			sys_verify(filt(filter, n));
		}
		break;

	case CAN_IOCTL_ISR_RX0:
		{
			CANx->IE &= ~FDCAN_IE_RF0NE;
			can_isr_on_rx0 = va_arg(args, can_rx_handler_t);
			if(can_isr_on_rx0) {
				CANx->IR |= FDCAN_IR_RF0N;
				CANx->IE |= FDCAN_IE_RF0NE;
				CANx->ILS &= ~FDCAN_ILS_RXFIFO0;
				CANx->ILE |= 0x01; //EINT0=1
				HAL_NVIC_SetPriority(TIM16_FDCAN_IT0_IRQn, SYS_PRIORITY_DEF, SYS_PRIORITY_DEF);
				HAL_NVIC_EnableIRQ(TIM16_FDCAN_IT0_IRQn);
			}
			else {
				HAL_NVIC_DisableIRQ(TIM16_FDCAN_IT0_IRQn);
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

void TIM16_FDCAN_IT0_IRQHandler(void)
{
	//HAL_FDCAN_IRQHandler(&hfdcan1);
	if(can_isr_on_rx0) {
		can_msg_t msg;
		while(!erecv(0, &msg)) {
			can_isr_on_rx0(&can1, &msg);
		}
	}

	CANx->IR |= FDCAN_IR_RF0N;
}
