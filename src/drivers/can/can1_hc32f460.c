/*
 * 	miaofng@2022-03-13 initial version
 *  - 10 rxfifo(RB)
 *  - 1 primary(PTB, TBSEL=0) + 4 secondary txfifo(STB, TBSEL=1)
 *  - 8 acceptance filter(32bit_id + 32bit_mask, 1=ignore)
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "ulp/can.h"
#include <stdarg.h>
#include "hc32_ddl.h"

#define CANx M4_CAN
static IRQn_Type can_irqn;
static can_rx_handler_t can_isr_on_rx0;

#define TBUF_STB 0
#define TBUF_PTB 1

static void CAN1_IRQHandler(void);
static int filt(const can_filter_t *filter, int n);

static void init(const can_cfg_t *cfg)
{
	stc_can_init_config_t stcCanInitCfg;

	/*baudrate
	note: can_clk = XTAL = HSE/MRC(pls ref to page 112 of user-manual)
	suppose CAN_BAUD=1M, SEG_1 = 5, SEG_2 = 3, then:
	prediv = HSE_16M/CAN_BAUD/(SEG_1+SEG_2) = 16/1/8=2(range: 1-128)
	*/
	uint8_t seg1 = 5;
	uint8_t seg2 = 3;
	uint8_t prediv = HSE_VALUE / (seg1 + seg2) / cfg->baud;

	MEM_ZERO_STRUCT(stcCanInitCfg);
	stcCanInitCfg.stcCanBt.PRESC = prediv - 1u;
	stcCanInitCfg.stcCanBt.SEG_1 = seg1 - 2u;
	stcCanInitCfg.stcCanBt.SEG_2 = seg2 - 1u;
	stcCanInitCfg.stcCanBt.SJW   = 3u - 1u;

	stcCanInitCfg.stcWarningLimit.CanErrorWarningLimitVal = 10u;
	stcCanInitCfg.stcWarningLimit.CanWarningLimitVal = 16u-1u;

	stcCanInitCfg.enCanRxBufAll  = CanRxNormal;
	stcCanInitCfg.enCanRxBufMode = CanRxBufNotStored;
	stcCanInitCfg.enCanSAck      = CanSelfAckEnable;
	stcCanInitCfg.enCanSTBMode   = CanSTBFifoMode;

	stcCanInitCfg.pstcFilter     = NULL;
	stcCanInitCfg.u8FilterCount  = 0;

	//<< Enable can peripheral clock and buffer(ram)
	PWC_RamOpMdConfig(HighSpeedMd);
	PWC_RamPwrdownCmd(PWC_RAMPWRDOWN_CAN, Enable);
	PWC_Fcg1PeriphClockCmd(PWC_FCG1_PERIPH_CAN, Enable);

	CAN_Init(&stcCanInitCfg);
	filt(NULL, 1); //rx all

	int ch = sys_resource_malloc("IRQ", "CAN1_INT");
	if(ch >= 0) {
		can_irqn = (IRQn_Type) ch;
		stc_irq_regi_conf_t     stcIrqRegiConf;
		stcIrqRegiConf.enIRQn = can_irqn;
		stcIrqRegiConf.enIntSrc = INT_CAN_INT;
		stcIrqRegiConf.pfnCallback = &CAN1_IRQHandler;
		enIrqRegistration(&stcIrqRegiConf);
	}

	NVIC_SetPriority(can_irqn, DDL_IRQ_PRIORITY_DEFAULT);
	NVIC_ClearPendingIRQ(can_irqn);
	NVIC_EnableIRQ(can_irqn);
}

static int filt(const can_filter_t *filter, int n)
{
	static const can_filter_t filter_rx_all = {
		.cid = 0,
		.msk = 0, //ignore all
	};

	int ecode = -1;
	if((filter == NULL) || (n == 0)) {
		filter = &filter_rx_all;
		n      = 1;
	}

	sys_verify(n <= 8);

	/*configurable only when at sw rst status
	note: follow reg will be reset(page 917 of the manual)
	RBALL(Receive Buffer stores ALL data frames)
	EWL(Error Waring Limit)
	backup them before sw reset???
	*/
	#define CAN_ACF_ID_REG_SEL                  ((uint8_t)0x00u)
	#define CAN_ACF_MASK_REG_SEL                ((uint8_t)0x01u)
	#define CAN_RESET_ENABLE() (CANx->CFG_STAT_f.RESET = 1u)
	#define CAN_RESET_DISABLE() do{ \
		do{ \
			CANx->CFG_STAT_f.RESET = 0u; \
		}while(CANx->CFG_STAT_f.RESET); \
	}while(0)

	CAN_RESET_ENABLE();
	CANx->ACFEN = 0; //disable all filter banks

	for(int i = 0; i < n; i ++) {
		uint32_t cid = filter[i].cid;
		uint32_t msk = ~filter[i].msk; //1->ignore the bit

		CANx->ACFCTRL_f.ACFADR  = i;
		CANx->ACFCTRL_f.SELMASK = CAN_ACF_ID_REG_SEL;
		CANx->ACF               = cid;
		CANx->ACFCTRL_f.SELMASK = CAN_ACF_MASK_REG_SEL;
		CANx->ACF               = msk;
		CANx->ACF_f.AIDEE       = filter[i].msk & CAN_MSK_IDE ? 1 : 0; //match IDE?
		CANx->ACF_f.AIDE        = filter[i].cid & CAN_MSK_IDE ? 1 : 0;

		//enable the filter bank
		CANx->ACFEN |= 1 << i;
	}
	ecode = 0;

error:
	CAN_RESET_DISABLE();
	return ecode;
}

/*use 4 STB to send*/
static int send_stb(const can_msg_t *msg)
{
	stc_can_txframe_t stcTxFrame;
	MEM_ZERO_STRUCT(stcTxFrame);
	stcTxFrame.Control_f.DLC = msg->dlc;
	stcTxFrame.Control_f.IDE = msg->ide;

	if(msg->ide) stcTxFrame.ExtID = msg->id;
	else stcTxFrame.StdID = msg->id;

	//copy data
	for(int i = 0; i < msg->dlc; i ++) {
		stcTxFrame.Data[i] = msg->data[i];
	}

	//wait until there's a STB slot available
	while(1) {
		en_can_tx_buf_status_t tx_status = (en_can_tx_buf_status_t) CANx->TCTRL_f.TSSTAT;
		if(tx_status != CanTxBufFull)
			break;
	}

	stcTxFrame.enBufferSel = CanSTBSel;
	CAN_SetFrame(&stcTxFrame);
	CAN_TransmitCmd(CanSTBTxAllCmd);
	return 0;
}

/*use 1 PTB to send*/
static int send_ptb(const can_msg_t *msg)
{
	stc_can_txframe_t stcTxFrame;
	MEM_ZERO_STRUCT(stcTxFrame);
	stcTxFrame.Control_f.DLC = msg->dlc;
	stcTxFrame.Control_f.IDE = msg->ide;

	if(msg->ide) stcTxFrame.ExtID = msg->id;
	else stcTxFrame.StdID = msg->id;

	//copy data
	for(int i = 0; i < msg->dlc; i ++) {
		stcTxFrame.Data[i] = msg->data[i];
	}

	//wait until PTB available
	while(1) {
		/*Transmit Primary Enable bit keeps 1 until msg been sent*/
		int TPE = CANx->TCMD & CanPTBTxCmd;
		if(!TPE)
			break;
	}

	stcTxFrame.enBufferSel = CanPTBSel;
	CAN_SetFrame(&stcTxFrame);
	CAN_TransmitCmd(CanPTBTxCmd);
	return 0;
}

static int recv(can_msg_t *msg)
{
	int ecode = -1;
	en_can_rx_buf_status_t rx_status = (en_can_rx_buf_status_t)CANx->RCTRL_f.RSTAT;
	if(rx_status != CanRxBufEmpty) {
		stc_can_rxframe_t stcRxFrame;
		CAN_Receive(&stcRxFrame);
		msg->ide = stcRxFrame.Cst.Control_f.IDE;
		msg->rtr = stcRxFrame.Cst.Control_f.RTR;
		msg->dlc = stcRxFrame.Cst.Control_f.DLC;
		msg->id  = msg->ide ? stcRxFrame.ExtID : stcRxFrame.StdID;
		for(int i = 0; i < msg->dlc; i ++) {
			msg->data[i] = stcRxFrame.Data[i];
		}
		ecode = 0;
	}
	return ecode;
}

void flush_tx(int tbuf)
{
	if(tbuf & (1 << TBUF_STB)) CAN_TransmitCmd(CanSTBTxAbortCmd);
	if(tbuf & (1 << TBUF_PTB)) CAN_TransmitCmd(CanPTBTxAbortCmd);
}

void flush_rx(void)
{
	while(1) {
		en_can_rx_buf_status_t rx_status = (en_can_rx_buf_status_t)CANx->RCTRL_f.RSTAT;
		if(rx_status == CanRxBufEmpty)
			break;

		//release the rbuf and point to next slot
		CANx->RCTRL_f.RREL = 1u;
	}
}

int ioctl(int cmd, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, cmd);

	switch(cmd) {
	case CAN_IOCTL_FLUSH_TX:
		flush_tx(-1);
		break;
	case CAN_IOCTL_FLUSH_TX0:
	case CAN_IOCTL_FLUSH_TX1: {
			int mailbox = cmd - CAN_IOCTL_FLUSH_TX0;
			flush_tx(mailbox);
		}
		break;

	case CAN_IOCTL_FLUSH_RX:
	case CAN_IOCTL_FLUSH_RX0:
		flush_rx();
		break;

	case CAN_IOCTL_TX0: {
			const can_msg_t *msg = va_arg(args, const can_msg_t *);
			sys_verify(!send_stb(msg));
		}
		break;

	case CAN_IOCTL_TX1: {
			const can_msg_t *msg = va_arg(args, const can_msg_t *);
			sys_verify(!send_ptb(msg));
		}
		break;

	case CAN_IOCTL_RX0: {
			can_msg_t *msg = va_arg(args, can_msg_t *);
			sys_verify(!recv(msg));
		}
		break;

	case CAN_IOCTL_FILT_RX0: {
			const can_filter_t *filter = va_arg(args, const can_filter_t*);
			int n = va_arg(args, int);
			sys_verify(filt(filter, n));
		}
		break;

	case CAN_IOCTL_ISR_RX0: {
			CAN_IrqCmd(CanRxIrqEn, Disable);
			can_isr_on_rx0 = va_arg(args, can_rx_handler_t);
			if(can_isr_on_rx0) {
				CAN_IrqCmd(CanRxIrqEn, Enable);
				NVIC_EnableIRQ(can_irqn);
			}
			else {
				NVIC_DisableIRQ(can_irqn);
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
	.send = send_stb,
	.recv = recv,
	.filt = filt,
	.ioctl = ioctl,
	.regs = CANx,
};

static void CAN1_IRQHandler(void)
{
	typedef union {
		uint8_t data;
		stc_can_rtif_field_t;
	} irq_flag_t;

	irq_flag_t irq_flags;
	irq_flags.data = CANx->RTIF;
	CANx->RTIF = irq_flags.data;

	if(irq_flags.RIF) {
		CAN_IrqCmd(CanRxIrqEn, Disable);
		if(can_isr_on_rx0) {
			can_msg_t msg;
			while(!recv(&msg)) {
				can_isr_on_rx0(&can1, &msg);
			}
		}
		CAN_IrqCmd(CanRxIrqEn, Enable);
	}
}
