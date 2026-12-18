/*
 * CVM0146 FlexCAN0 driver (classic CAN)
 *
 * Self-contained instance driver.
 * Kvaser CH1 <-> CAN0
 */

#include "ulp/sys.h"
#include "ulp/can.h"
#include <stdarg.h>
#include <string.h>

#define CVM_CAN_RX_MB_MAX 16
#define CVM_CAN_TX_MB_MAX 16

#define CVM_MB_CS_CODE(cs) (((cs) >> MESSAGE_BUFFER_CS_CODE_SHIFT) & 0xF)
#define CVM_MB_CS_CODE_INACTIVE 0x0
#define CVM_MB_CS_CODE_TX_INACTIVE 0x8
#define CVM_MB_CS_CODE_TX_REQUEST 0xC
#define CVM_MB_CS_CODE_TX_REMOTE 0xE
#define CVM_MB_CS_CODE_ABORT 0x9

typedef struct {
	FlexCanDrvType *drv;
	const can_bus_t *bus;
	IRQn_Type irq_mb;
	IRQn_Type irq_ored;
	IRQn_Type irq_err;
	uint8_t nrx;     /* rx MB number (=max number of filter banks) */
	uint8_t ntx;     /* tx MB number */
	uint8_t tx_base; /* first tx MB index */
	can_rx_handler_t on_rx;
	can_err_handler_t on_err;
	uint16_t err_events;
} cvm_can_t;

/* classic CAN => always 8 byte data, 16 byte MB, 32 MB per RAM block */
static volatile uint32_t *cvm_can_mb_ptr(FlexCanDrvType *drv, uint8_t mb)
{
	return (uint32_t *)(FlexCanReg_GetMsgBufferStartAddr(drv->flexCanReg) + 16u * mb);
}

static int cvm_can_freeze(cvm_can_t *dev)
{
	FlexCanRegType *reg = dev->drv->flexCanReg;
	FlexCanReg_SetFreezeMode(reg, true);
	FlexCanReg_SetHaltMode(reg, true);
	for (unsigned retry = 0; retry < 100000; ++retry) {
		if (FlexCanReg_GetFreezeAck(reg) && FlexCanReg_GetNotReadyFlag(reg))
			return 0;
	}
	FlexCanReg_SetHaltMode(reg, false);
	return -1;
}

static int cvm_can_unfreeze(cvm_can_t *dev)
{
	FlexCanRegType *reg = dev->drv->flexCanReg;
	FlexCanReg_SetFreezeMode(reg, false);
	FlexCanReg_SetHaltMode(reg, false);
	for (unsigned retry = 0; retry < 100000; ++retry) {
		if (!FlexCanReg_GetFreezeAck(reg))
			return 0;
	}
	return -1;
}

static void cvm_can_flush_rx(cvm_can_t *dev)
{
	for(int i = 0; i < dev->nrx; i ++) {
		FlexCanDrv_ClearMsgObjFlag(dev->drv, (uint8_t)i);
	}
}

static void cvm_can_flush_tx(cvm_can_t *dev, int tbuf)
{
	for(int i = 0; i < dev->ntx; i ++) {
		if((tbuf >= 0) && (tbuf != i))
			continue;
		int mb = dev->tx_base + i;
		volatile uint32_t *p = cvm_can_mb_ptr(dev->drv, (uint8_t)mb);
		uint32_t code = CVM_MB_CS_CODE(p[0]);
		if((code == CVM_MB_CS_CODE_TX_REQUEST) || (code == CVM_MB_CS_CODE_TX_REMOTE)) {
			FlexCanDrv_MsgObjType mo;
			memset(&mo, 0, sizeof(mo));
			mo.msgBufId = (uint8_t) mb;
			FlexCanDrv_AbortPendingTxMsg(dev->drv, &mo);
		}
	}
}

static void cvm_can_init(cvm_can_t *dev, const can_cfg_t *cfg)
{
	FlexCanDrvType *drv = dev->drv;
	uint32_t clk = 0;
	uint16_t total;

	if(cfg == NULL)
		return;
	if((cfg->baud < 1000) || (cfg->baud > 1000000))
		return;
	if(!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_APB, &clk) || (clk == 0))
		return;

	NVIC_DisableIRQ(dev->irq_mb);
	NVIC_DisableIRQ(dev->irq_ored);
	NVIC_DisableIRQ(dev->irq_err);
	NVIC_ClearPendingIRQ(dev->irq_mb);
	NVIC_ClearPendingIRQ(dev->irq_ored);
	NVIC_ClearPendingIRQ(dev->irq_err);

	dev->on_rx = NULL;
	dev->on_err = NULL;
	dev->err_events = 0;

	FlexCanDrv_ControllerCfgType cc;
	memset(&cc, 0, sizeof(cc));
	FlexCanDrv_GetDefaultCfg(&cc);
	cc.clkSrc = FLEXCANDRV_CLKSRC_CHICLK;
	cc.fdEnable = false;
	cc.fdISOEnable = false;
	cc.fifoEnable = false;
	cc.enhancefifoEnable = false;
	cc.dmaEnable = false;
	cc.msgBufDataLenSel = FLEXCANDRV_MB_SIZE_BYTE_8;
	cc.individualMaskEnable = true;
	cc.loopbackEnable = cfg->loopback ? true : false;
	cc.listenMode = cfg->silent ? true : false;
	cc.busoffIntEnable = true;
	cc.errorIntEnable = true;
	cc.warningIntEnable = true;

	FlexCanDrv_BitTimingCalc(&cc.bitTiming, clk, cfg->baud, 7500, 2000, 0);

	total = 32u * drv->initHwPar.canRamNum;
	uint16_t nrx = total / 2;
	if(nrx > CVM_CAN_RX_MB_MAX)
		nrx = CVM_CAN_RX_MB_MAX;
	if(nrx < 1)
		nrx = 1;
	uint16_t ntx = total - nrx;
	if(ntx > CVM_CAN_TX_MB_MAX)
		ntx = CVM_CAN_TX_MB_MAX;
	if(ntx < 1)
		ntx = 1;
	dev->nrx = (uint8_t) nrx;
	dev->tx_base = (uint8_t) nrx;
	dev->ntx = (uint8_t) ntx;

	/*
	 * Only MB0 is active after init (accept all). The other RX MBs stay
	 * inactive until filt() is called, otherwise every accept-all MB
	 * would store a copy of the same frame.
	 */
	static FlexCanDrv_MsgCfgType cfgs[CVM_CAN_RX_MB_MAX + CVM_CAN_TX_MB_MAX];
	memset(cfgs, 0, sizeof(cfgs));
	uint8_t ncfg = 0;

	cfgs[ncfg].msgBufId = 0;
	cfgs[ncfg].msgBufLen = 1;
	cfgs[ncfg].msgId = 0;
	cfgs[ncfg].isExtMsgId = false;
	cfgs[ncfg].msgType = FLEXCANDRV_MSGTYPE_RX;
	cfgs[ncfg].dlc = DLC_BYTE_8;
	cfgs[ncfg].isFd = false;
	cfgs[ncfg].intEnable = true;
	cfgs[ncfg].individualMask = 0; /* rx all */
	ncfg ++;

	for(int i = 0; i < ntx; i ++) {
		cfgs[ncfg].msgBufId = (uint16_t)(nrx + i);
		cfgs[ncfg].msgBufLen = 1;
		cfgs[ncfg].msgId = 0;
		cfgs[ncfg].isExtMsgId = false;
		cfgs[ncfg].msgType = FLEXCANDRV_MSGTYPE_TX;
		cfgs[ncfg].dlc = DLC_BYTE_8;
		cfgs[ncfg].isFd = false;
		cfgs[ncfg].intEnable = false;
		cfgs[ncfg].individualMask = 0;
		ncfg ++;
	}
	cc.msgNum = ncfg;
	cc.msgCfg = cfgs;

	FlexCanDrv_Configure(drv, &cc);

	/*
	 * EACEN=1 makes the IDE/RTR mask bits usable, so a mask of 0 really
	 * means "accept everything" (standard and extended frames).
	 * EACEN can only be written in freeze mode.
	 */
	if (cvm_can_freeze(dev)) {
		dev->nrx = dev->ntx = 0;
		return;
	}
	FlexCanReg_SetCtrl2Eacen(drv->flexCanReg, 1);
	if (cvm_can_unfreeze(dev)) {
		dev->nrx = dev->ntx = 0;
		return;
	}

	NVIC_SetPriority(dev->irq_mb, SYS_PRIORITY_DEF);
	NVIC_SetPriority(dev->irq_ored, SYS_PRIORITY_DEF);
	NVIC_SetPriority(dev->irq_err, SYS_PRIORITY_DEF);
}

static int cvm_can_send_mb(cvm_can_t *dev, uint8_t mb, uint32_t id, uint32_t ide,
	uint32_t rtr, uint16_t len, const uint8_t *data)
{
	FlexCanDrvType *drv = dev->drv;

	if(len > 8)
		return -1;

	volatile uint32_t *p = cvm_can_mb_ptr(drv, mb);
	uint32_t code = CVM_MB_CS_CODE(p[0]);
	if ((code != CVM_MB_CS_CODE_INACTIVE) && (code != CVM_MB_CS_CODE_TX_INACTIVE))
		return -1; /* mailbox still pending / aborting */

	FlexCanDrv_ClearMsgObjFlag(drv, mb);
	FlexCanDrv_MsgCfgType mc;
	memset(&mc, 0, sizeof(mc));
	mc.msgBufId = mb;
	mc.msgBufLen = 1;
	mc.msgId = id & CAN_MSK_EID;
	mc.isExtMsgId = ide ? true : false;
	mc.msgType = FLEXCANDRV_MSGTYPE_TX;
	mc.dlc = (FlexCanDrv_DLCType) len;
	mc.isFd = false;
	mc.intEnable = false;
	mc.individualMask = 0;
	FlexCanDrv_CfgMsgObj(drv, &mc, mb);

	p = cvm_can_mb_ptr(drv, mb);
	if(rtr)
		p[0] |= MESSAGE_BUFFER_CS_RTR_MASK;
	else
		p[0] &= ~MESSAGE_BUFFER_CS_RTR_MASK;

	FlexCanDrv_MsgObjType mo;
	memset(&mo, 0, sizeof(mo));
	mo.msgBufId = mb;
	memcpy(mo.data, data, len);
	FlexCanDrv_SetTxMsg(drv, &mo);

	/* DATA(1100b) for data frame, REMOTE(1110b) for remote request */
	uint32_t start = rtr ? CVM_MB_CS_CODE_TX_REMOTE : CVM_MB_CS_CODE_TX_REQUEST;
	p[0] = (p[0] & ~MESSAGE_BUFFER_CS_CODE_MASK) | (start << MESSAGE_BUFFER_CS_CODE_SHIFT);
	return 0;
}

static int cvm_can_send_slot(cvm_can_t *dev, int slot, const can_msg_t *msg)
{
	if((slot < 0) || (slot >= dev->ntx) || (msg == NULL) || (msg->dlc > 8))
		return -1;

	uint32_t cid = msg->id;
	uint32_t ide = (cid & CAN_CID_IDE) ? 1 : msg->ide;
	uint32_t rtr = (cid & CAN_CID_RTR) ? 1 : msg->rtr;
	cid &= CAN_MSK_EID;
	if(cid > CAN_MSK_SID)
		ide = 1;
	return cvm_can_send_mb(dev, (uint8_t)(dev->tx_base + slot), cid, ide, rtr, msg->dlc, msg->data);
}

static int cvm_can_send(cvm_can_t *dev, const can_msg_t *msg)
{
	for(int i = 0; i < dev->ntx; i ++) {
		if(!cvm_can_send_slot(dev, i, msg))
			return 0;
	}
	return -1;
}

static int cvm_can_recv(cvm_can_t *dev, can_msg_t *msg)
{
	FlexCanDrvType *drv = dev->drv;

	if(msg == NULL)
		return -1;

	for(int i = 0; i < dev->nrx; i ++) {
		if(!FlexCanDrv_GetMsgObjFlag(drv, (uint8_t)i))
			continue;

		volatile uint32_t *p = cvm_can_mb_ptr(drv, (uint8_t)i);
		uint32_t cs = p[0];
		uint32_t code = CVM_MB_CS_CODE(cs);
		if(code & 0x1)
			continue; /* BUSY: hardware is updating this MB */

		FlexCanDrv_ClearMsgObjFlag(drv, (uint8_t)i);

		FlexCanDrv_MsgObjType mo;
		memset(&mo, 0, sizeof(mo));
		mo.msgBufId = (uint8_t)i;
		FlexCanDrv_GetRxMsg(drv, &mo);

		memset(msg, 0, sizeof(*msg));
		msg->id = mo.msgId;
		msg->ide = (cs & MESSAGE_BUFFER_CS_IDE_MASK) ? 1 : 0;
		msg->rtr = (cs & MESSAGE_BUFFER_CS_RTR_MASK) ? 1 : 0;
		msg->dlc = (mo.dlc > 8) ? 8 : mo.dlc;
		memcpy(msg->data, mo.data, msg->dlc);
		return 0;
	}
	return -1;
}

static int cvm_can_filt(cvm_can_t *dev, const can_filter_t *filter, int n)
{
	static const can_filter_t filter_rx_all = { .cid = 0, .msk = 0 };

	if(n < 0)
		return -1;
	if((filter == NULL) || (n == 0)) {
		filter = &filter_rx_all;
		n = 1;
	}
	if(n > dev->nrx)
		return -1;

	if (cvm_can_freeze(dev))
		return -1;

	/* deactivate all rx MBs and clear pending flags first */
	for(int i = 0; i < dev->nrx; i ++) {
		volatile uint32_t *p = cvm_can_mb_ptr(dev->drv, (uint8_t)i);
		p[0] &= ~MESSAGE_BUFFER_CS_CODE_MASK;
		FlexCanDrv_ClearMsgObjFlag(dev->drv, (uint8_t)i);
	}

	for(int i = 0; i < n; i ++) {
		uint32_t cid = filter[i].cid & CAN_MSK_EID;
		uint32_t msk = filter[i].msk & CAN_MSK_EID;
		uint32_t ide = (filter[i].cid & CAN_CID_IDE) ? 1 : 0;
		if(!ide)
			ide = (cid > CAN_MSK_SID) || (msk > CAN_MSK_SID);

		uint32_t mask = ide ? msk : ((msk & CAN_MSK_SID) << 18);
		/* FlexCAN mask layout: bit31=RTR, bit30=IDE */
		if(filter[i].msk & CAN_MSK_RTR)
			mask |= 1u << 31;
		if(filter[i].msk & CAN_MSK_IDE)
			mask |= 1u << 30;

		FlexCanDrv_MsgCfgType mc;
		memset(&mc, 0, sizeof(mc));
		mc.msgBufId = (uint16_t)i;
		mc.msgBufLen = 1;
		mc.msgId = ide ? cid : (cid & CAN_MSK_SID);
		mc.isExtMsgId = ide ? true : false;
		mc.msgType = FLEXCANDRV_MSGTYPE_RX;
		mc.dlc = DLC_BYTE_8;
		mc.isFd = false;
		mc.intEnable = true;
		mc.individualMask = mask;
		FlexCanDrv_CfgMsgObj(dev->drv, &mc, (uint8_t)i);

		/* RTR is a C/S bit, not part of the ID word */
		if(filter[i].msk & CAN_MSK_RTR) {
			volatile uint32_t *p = cvm_can_mb_ptr(dev->drv, (uint8_t)i);
			if(filter[i].cid & CAN_CID_RTR)
				p[0] |= MESSAGE_BUFFER_CS_RTR_MASK;
			else
				p[0] &= ~MESSAGE_BUFFER_CS_RTR_MASK;
		}
	}

	return cvm_can_unfreeze(dev);
}

static uint16_t cvm_can_err_events(const FlexCanDrv_ErrStatusType *es)
{
	uint16_t ev = 0;
	if(es->bit1Err) ev |= CAN_ERR_BIT1;
	if(es->bit0Err) ev |= CAN_ERR_BIT0;
	if(es->ackErr) ev |= CAN_ERR_ACK;
	if(es->crcErr) ev |= CAN_ERR_CRC;
	if(es->formErr) ev |= CAN_ERR_FORM;
	if(es->stuffErr) ev |= CAN_ERR_STUFF;
	if(es->txWarning) ev |= CAN_ERR_TX_WARN;
	if(es->rxWarning) ev |= CAN_ERR_RX_WARN;
	if(es->busOffInt) ev |= CAN_ERR_BUS_OFF;
	if(es->busOffDoneInt) ev |= CAN_ERR_BUS_OFF_DONE;
	if(es->errOvr) ev |= CAN_ERR_OVERFLOW;
	return ev;
}

static int cvm_can_status(cvm_can_t *dev, can_status_t *status)
{
	FlexCanDrv_ErrStatusType es;

	if (!status || !dev->nrx)
		return -1;

	memset(&es, 0, sizeof(es));
	FlexCanDrv_GetErrorStatusFlag(dev->drv, &es);
	dev->err_events |= cvm_can_err_events(&es);

	memset(status, 0, sizeof(*status));
	status->state = (can_node_state_t) es.fltConfSts;
	status->tec = FlexCanReg_GetEcrTxerrcnt(dev->drv->flexCanReg);
	status->rec = FlexCanReg_GetEcrRxerrcnt(dev->drv->flexCanReg);
	status->events = dev->err_events;
	return 0;
}

static void cvm_can_rx_isr(cvm_can_t *dev)
{
	can_msg_t msg;

	if(dev->on_rx == NULL)
		return;

	while(dev->on_rx && cvm_can_recv(dev, &msg) == 0)
		dev->on_rx(dev->bus, &msg);
}

static void cvm_can_err_isr(cvm_can_t *dev)
{
	FlexCanDrv_ErrStatusType es;
	can_status_t status;

	memset(&es, 0, sizeof(es));
	FlexCanDrv_GetErrorStatusFlag(dev->drv, &es);
	dev->err_events |= cvm_can_err_events(&es);

	/* same clear policy as the vendor flexcan_busoff example */
	uint32_t mask = (es.fltConfSts == FLEXCANDRV_FLTCONFSTS_BUSOFF)
		? FLEXCANDRV_ESR_STATUS_BOFFINT_MASK
		: FLEXCANDRV_ERR_STATUS_MASK_ALL;
	FlexCanDrv_ClearErrStatusFlag(dev->drv, mask);

	if(dev->on_err) {
		if(!cvm_can_status(dev, &status))
			dev->on_err(dev->bus, &status);
	}
}

static void cvm_can_set_rx_irq(cvm_can_t *dev)
{
	if(dev->on_rx) {
		NVIC_ClearPendingIRQ(dev->irq_mb);
		NVIC_EnableIRQ(dev->irq_mb);
	}
	else {
		NVIC_DisableIRQ(dev->irq_mb);
	}
}

static int cvm_can_ioctl(cvm_can_t *dev, int cmd, va_list args)
{
	switch(cmd) {
	case CAN_IOCTL_FLUSH_TX0:
	case CAN_IOCTL_FLUSH_TX1:
	case CAN_IOCTL_FLUSH_TX2:
		cvm_can_flush_tx(dev, cmd - CAN_IOCTL_FLUSH_TX0);
		return 0;
	case CAN_IOCTL_FLUSH_TX:
		cvm_can_flush_tx(dev, -1);
		return 0;

	case CAN_IOCTL_FLUSH_RX:
	case CAN_IOCTL_FLUSH_RX0:
		cvm_can_flush_rx(dev);
		return 0;

	case CAN_IOCTL_TX0:
	case CAN_IOCTL_TX1:
	case CAN_IOCTL_TX2: {
			const can_msg_t *msg = va_arg(args, const can_msg_t *);
			return cvm_can_send_slot(dev, cmd - CAN_IOCTL_TX0, msg);
		}

	case CAN_IOCTL_RX0: {
			can_msg_t *msg = va_arg(args, can_msg_t *);
			return cvm_can_recv(dev, msg);
		}

	case CAN_IOCTL_FILT_RX0: {
			const can_filter_t *filter = va_arg(args, const can_filter_t *);
			int n = va_arg(args, int);
			return cvm_can_filt(dev, filter, n);
		}

	case CAN_IOCTL_ISR_RX0: {
			dev->on_rx = va_arg(args, can_rx_handler_t);
			cvm_can_set_rx_irq(dev);
			return 0;
		}

	case CAN_IOCTL_ISR_ERR: {
			dev->on_err = va_arg(args, can_err_handler_t);
			if(dev->on_err) {
				NVIC_ClearPendingIRQ(dev->irq_ored);
				NVIC_ClearPendingIRQ(dev->irq_err);
				NVIC_EnableIRQ(dev->irq_ored);
				NVIC_EnableIRQ(dev->irq_err);
			}
			else {
				NVIC_DisableIRQ(dev->irq_ored);
				NVIC_DisableIRQ(dev->irq_err);
			}
			return 0;
		}

	case CAN_IOCTL_CLEAR_ERR:
		dev->err_events = 0;
		FlexCanDrv_ClearErrStatusFlag(dev->drv, FLEXCANDRV_ERR_STATUS_MASK_ALL);
		return 0;

	default:
		return -1;
	}
}

static cvm_can_t dev = {
	.drv = &cvm_mcu.flexCanDrv0,
	.bus = &can0,
	.irq_mb = CAN0_ORed_0_15_MB_IRQn,
	.irq_ored = CAN0_ORed_IRQn,
	.irq_err = CAN0_Error_IRQn,
};

void CAN0_ORed_0_15_MB_Handler(void) { cvm_can_rx_isr(&dev); }
void CAN0_ORed_Handler(void) { cvm_can_err_isr(&dev); }
void CAN0_Error_Handler(void) { cvm_can_err_isr(&dev); }

static void can0_init(const can_cfg_t *cfg) { cvm_can_init(&dev, cfg); }
static int can0_send(const can_msg_t *msg) { return cvm_can_send(&dev, msg); }
static int can0_recv(can_msg_t *msg) { return cvm_can_recv(&dev, msg); }
static int can0_filt(const can_filter_t *filter, int n) { return cvm_can_filt(&dev, filter, n); }
static int can0_status(can_status_t *status) { return cvm_can_status(&dev, status); }
static int can0_ioctl(int cmd, ...)
{
	va_list args;
	va_start(args, cmd);
	int ecode = cvm_can_ioctl(&dev, cmd, args);
	va_end(args);
	return ecode;
}

const can_bus_t can0 = {
	.init = can0_init,
	.send = can0_send,
	.recv = can0_recv,
	.filt = can0_filt,
	.ioctl = can0_ioctl,
	.regs = CAN0,
	.status = can0_status,
};
