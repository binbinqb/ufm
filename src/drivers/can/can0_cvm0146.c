/**
 * @file    can0_cvm0146.c
 * @brief   CVM0146 FlexCAN0 driver for Classic CAN.
 * @details This instance owns its mailbox resources, error latch and interrupt callbacks.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-24 (UFM revision)
 */
/*
前台主动调用（EVB 接线：Kvaser CH1 ↔ CAN0）
对外函数表 can0（can_bus_t）:
can0.init(cfg)      → can_init → can_freeze / can_unfreeze
can0.send(msg)      → can_send → can_send_slot → can_send_mb → can_mb_ptr
can0.recv(msg)      → can_poll_recv → can_recv → can_mb_ptr
can0.filt(f, n)     → can_filter → can_freeze / can_unfreeze → can_mb_ptr
can0.status(&st)    → can_status → can_record_errors / can_err_events
can0.ioctl(cmd,...) → can_ioctl → handle_ioctl → 分派到下列命令
ioctl 命令分派（handle_ioctl）:
FLUSH_RX0 / FLUSH_RX → can_flush_rx           仅前台拥有 RX 时清标志
FLUSH_TX0/1/2        → can_flush_tx(slot)     只 abort 指定 TX 邮箱
FLUSH_TX             → can_flush_tx(-1)       全部 TX 邮箱
TX0 / TX1 / TX2      → can_send_slot(slot)    → can_send_mb → can_mb_ptr
RX0                  → can_poll_recv → can_recv → can_mb_ptr
FILT_RX0             → can_filter             无 RX 回调才配置过滤
ISR_RX0              → can_set_rx_irq         装 on_rx，开关 MB 中断
ISR_ERR              → handle_ioctl 内联      装 on_err，开关 ORed/Error 中断
CLEAR_ERR            → handle_ioctl 内联      清诊断锁存与实际观测到的 W1C；保留断链代际
硬件中断
CAN0_ORed_0_15_MB_Handler → can_rx_isr → can_recv → dev.on_rx
CAN0_ORed_Handler         → can_err_isr ┐
CAN0_Error_Handler        → can_err_isr ┘ → 记录状态/代际 → 恢复 IRQ mask → ISR 内通知 dev.on_err

底层支撑（被多处调用）:
can_mb_ptr(mb)    ← can_flush_tx / can_send_mb / can_recv / can_filter   算邮箱寄存器地址
can_freeze()      ← can_init / can_filter    进冻结，等 ACK（10 万次读）
can_unfreeze()    ← can_init / can_filter    退冻结，等 ACK
can_err_events()  ← can_status / can_err_isr    SDK 错误位 → CAN_ERR_* 并 OR 锁存
can_record_errors() ← status / ISR / CLEAR_ERR  BOFFINT 每个可观察批次计代
can_set_rx_irq()  ← handle_ioctl(ISR_RX0)    只在 on_rx 非空时 EnableIRQ

*/

#include "ulp/sys.h"
#include "ulp/can.h"
#include <stdarg.h>
#include <string.h>

#define CVM_CAN_RX_MB_MAX 16
#define CVM_CAN_TX_MB_MAX 16

#define CVM_MB_CS_CODE(cs) (((cs) >> MESSAGE_BUFFER_CS_CODE_SHIFT) & 0xF)
#define CVM_MB_CS_CODE_INACTIVE 0x0
#define CVM_MB_CS_CODE_RX_FULL 0x2
#define CVM_MB_CS_CODE_RX_OVERRUN 0x6
#define CVM_MB_CS_CODE_TX_INACTIVE 0x8
#define CVM_MB_CS_CODE_TX_REQUEST 0xC
#define CVM_MB_CS_CODE_TX_REMOTE 0xE
#define CVM_MB_CS_CODE_TX_ABORT 0x9

typedef struct {
	FlexCanDrvType *drv;
	const can_bus_t *bus;
	IRQn_Type irq_mb;
	IRQn_Type irq_ored;
	IRQn_Type irq_err;
	uint8_t rx_count;     /* 接收邮箱数量，也是滤波器数量上限 */
	uint8_t tx_count;     /* 发送邮箱数量 */
	uint8_t tx_base; /* 第一个发送邮箱的硬件编号 */
	can_rx_handler_t on_rx;
	can_err_handler_t on_err;
	uint16_t err_events;
	bool err_notify_pending; /**< A status poll observed details before the subscribed IRQ. */
	bool bus_off_reported; /**< Pending BOFFINT already counted for the error ISR. */
	uint32_t bus_off_generation; /**< Observed Bus-Off batches; retained across reinit. */
} cvm_can_t;

static cvm_can_t dev = {
	.drv = &cvm_mcu.flexCanDrv0,
	.bus = &can0,
	.irq_mb = CAN0_ORed_0_15_MB_IRQn,
	.irq_ored = CAN0_ORed_IRQn,
	.irq_err = CAN0_Error_IRQn,
};

/* 经典 CAN 每个邮箱占 16 字节，其中最多 8 字节用于数据。 */
static volatile uint32_t *can_mb_ptr(uint8_t mb)
{
	return (uint32_t *)(FlexCanReg_GetMsgBufferStartAddr(dev.drv->flexCanReg) + 16u * mb);
}

static int can_freeze(void)
{
	FlexCanRegType *reg = dev.drv->flexCanReg;
	FlexCanReg_SetFreezeMode(reg, true);
	FlexCanReg_SetHaltMode(reg, true);
	for (unsigned retry = 0; retry < 100000; ++retry) {
		if (FlexCanReg_GetFreezeAck(reg) && FlexCanReg_GetNotReadyFlag(reg))
			return 0;
	}
	FlexCanReg_SetHaltMode(reg, false);
	FlexCanReg_SetFreezeMode(reg, false);
	return -1;
}

static int can_unfreeze(void)
{
	FlexCanRegType *reg = dev.drv->flexCanReg;
	FlexCanReg_SetFreezeMode(reg, false);
	FlexCanReg_SetHaltMode(reg, false);
	for (unsigned retry = 0; retry < 100000; ++retry) {
		if (!FlexCanReg_GetFreezeAck(reg))
			return 0;
	}
	return -1;
}

/**
 * @brief 忙期丢帧也要完成邮箱服务，否则下一帧会被硬件标为覆盖。
 * @details 只清 IFLAG 没有服务 FULL 邮箱。读 CS 锁定，清标志后读 TIMER 解锁。
 *          同一邮箱只处理一次，避免持续总线流量阻塞前台。
 */
static int can_discard_pending_rx(void)
{
	if (!dev.rx_count || dev.on_rx != NULL)
		return -1;
	for (uint8_t mb = 0; mb < dev.rx_count; ++mb) {
		if (!FlexCanDrv_GetMsgObjFlag(dev.drv, mb))
			continue;
		const uint32_t code = CVM_MB_CS_CODE(can_mb_ptr(mb)[0]);
		if (code != CVM_MB_CS_CODE_RX_FULL && code != CVM_MB_CS_CODE_RX_OVERRUN) {
			(void)dev.drv->flexCanReg->TIMER;
			return -1;
		}
		FlexCanDrv_ClearMsgObjFlag(dev.drv, mb);
		(void)dev.drv->flexCanReg->TIMER;
	}
	return 0;
}

/** @brief Clear receive flags only when the foreground owns RX. */
static int can_flush_rx(void)
{
	if (!dev.rx_count || dev.on_rx != NULL)
		return -1;
	for (int i = 0; i < dev.rx_count; ++i)
		FlexCanDrv_ClearMsgObjFlag(dev.drv, (uint8_t)i);
	return 0;
}

/**
 * @brief TX0 完成后仅丢弃比应答更早的帧，保留紧跟应答的新请求。
 * @details 手册 45.5.11.3，收发邮箱在 ID 起点采样同一位时钟。
 *          仅供 500 kbit/s 轮询用户在清 RX 后 50 ms 内调用，短于半圈 65.536 ms。
 */
static int can_drop_before_tx0(void)
{
	FlexCanRegType *reg = dev.drv->flexCanReg;
	if (!dev.rx_count || !dev.tx_count || dev.on_rx != NULL)
		return -1;
	if ((reg->CTRL1 & FLEXCAN_CTRL1_TSYN_MASK) != 0U)
		return -1;
	if ((reg->CTRL2 & (FLEXCAN_CTRL2_TIMERSRC_MASK | FLEXCAN_CTRL2_TSTAMPCAP_MASK)) != 0U)
		return -1;
	if (!FlexCanDrv_GetMsgObjFlag(dev.drv, dev.tx_base))
		return -1;

	const uint16_t sent = (uint16_t)can_mb_ptr(dev.tx_base)[0];
	for (uint8_t mb = 0; mb < dev.rx_count; ++mb) {
		if (!FlexCanDrv_GetMsgObjFlag(dev.drv, mb))
			continue;

		/* 读 CS 锁住满邮箱。先处理旧标志，再读 TIMER 解锁，避免清掉随后到达的帧。 */
		const uint32_t cs = can_mb_ptr(mb)[0];
		const uint16_t delta = (uint16_t)((uint16_t)cs - sent);
		if (CVM_MB_CS_CODE(cs) != CVM_MB_CS_CODE_RX_FULL || delta == 0U || delta == 0x8000U) {
			(void)reg->TIMER;
			return -1;
		}
		if (delta > 0x8000U)
			FlexCanDrv_ClearMsgObjFlag(dev.drv, mb);
		(void)reg->TIMER;
	}
	return 0;
}

static int can_flush_tx(int slot)
{
	int failed = 0;

	if (!dev.tx_count || slot >= dev.tx_count)
		return -1;
	for (int i = 0; i < dev.tx_count; ++i) {
		if ((slot >= 0) && (slot != i))
			continue;
		int mb = dev.tx_base + i;
		volatile uint32_t *words = can_mb_ptr((uint8_t)mb);
		uint32_t code = CVM_MB_CS_CODE(words[0]);
		if ((code == CVM_MB_CS_CODE_TX_REQUEST) || (code == CVM_MB_CS_CODE_TX_REMOTE)) {
			FlexCanDrv_MsgObjType frame;
			memset(&frame, 0, sizeof(frame));
			frame.msgBufId = (uint8_t) mb;
			(void)FlexCanDrv_AbortPendingTxMsg(dev.drv, &frame);
			code = CVM_MB_CS_CODE(words[0]);
			if (code == CVM_MB_CS_CODE_TX_ABORT) {
				words[0] = (words[0] & ~MESSAGE_BUFFER_CS_CODE_MASK) |
					((uint32_t)CVM_MB_CS_CODE_TX_INACTIVE << MESSAGE_BUFFER_CS_CODE_SHIFT);
				code = CVM_MB_CS_CODE(words[0]);
			}
		}
		/* All selected slots must actually be reusable, including those
		 * that were not in a cancellable state at entry. */
		if (code != CVM_MB_CS_CODE_INACTIVE && code != CVM_MB_CS_CODE_TX_INACTIVE)
			failed = 1;
	}
	if (failed)
		return -1;
	return 0;
}

static int can_init(const can_cfg_t *cfg)
{
	FlexCanDrvType *drv = dev.drv;
	uint32_t clock_hz = 0;
	uint16_t total;

	/* 重新初始化失败时，不能继续使用上一次的邮箱和回调。 */
	NVIC_DisableIRQ(dev.irq_mb);
	NVIC_DisableIRQ(dev.irq_ored);
	NVIC_DisableIRQ(dev.irq_err);
	dev.rx_count = 0;
	dev.tx_count = 0;
	dev.tx_base = 0;
	dev.on_rx = NULL;
	dev.on_err = NULL;
	dev.err_events = 0;
	dev.err_notify_pending = false;
	dev.bus_off_reported = false;

	if (cfg == NULL)
		return CAN_INIT_INVALID;
	if ((cfg->baud < 1000) || (cfg->baud > 1000000))
		return CAN_INIT_INVALID;
	/* 旧调用者省略扩展参数时，沿用原有时序和中断优先级。 */
	uint16_t sample_point = cfg->sample_point;
	if (sample_point == 0U)
		sample_point = 7500U;
	if (sample_point != 7500U && sample_point != 8000U && sample_point != 8750U)
		return CAN_INIT_INVALID;
	if (cfg->tx_mailboxes > CVM_CAN_TX_MB_MAX)
		return CAN_INIT_INVALID;
	unsigned priority = cfg->irq_priority;
	if (priority == 0U)
		priority = SYS_PRIORITY_DEF;
	else if (priority != 2U && priority != 3U)
		return CAN_INIT_INVALID;
	if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_APB, &clock_hz) || (clock_hz == 0))
		return CAN_INIT_CLOCK;

	if (drv->initHwPar.canRamNum == 0)
		return CAN_INIT_NO_RAM;

	/* SDK 只搜索 8 到 126 个时间量子，预分频最大搜索到 1023。 */
	if (clock_hz < cfg->baud * 8U)
		return CAN_INIT_TIMING;
	if (clock_hz / 1023U / cfg->baud > 126U)
		return CAN_INIT_TIMING;

	NVIC_ClearPendingIRQ(dev.irq_mb);
	NVIC_ClearPendingIRQ(dev.irq_ored);
	NVIC_ClearPendingIRQ(dev.irq_err);

	FlexCanDrv_ControllerCfgType controller;
	memset(&controller, 0, sizeof(controller));
	FlexCanDrv_GetDefaultCfg(&controller);
	controller.clkSrc = FLEXCANDRV_CLKSRC_CHICLK;
	controller.fdEnable = false;
	controller.fdISOEnable = false;
	controller.fifoEnable = false;
	controller.enhancefifoEnable = false;
	controller.dmaEnable = false;
	controller.msgBufDataLenSel = FLEXCANDRV_MB_SIZE_BYTE_8;
	controller.individualMaskEnable = true;
	controller.loopbackEnable = cfg->loopback != 0;
	controller.listenMode = cfg->silent != 0;
	controller.busoffIntEnable = true;
	controller.errorIntEnable = true;
	controller.warningIntEnable = true;

	FlexCanDrv_BitTimingCalc(&controller.bitTiming, clock_hz, cfg->baud, sample_point, 2000, 0);

	/* SDK 写 CBT 时各段要减一，先挡住零值和字段溢出。 */
	const FlexCanDrv_BitTimingType *timing = &controller.bitTiming;
	if (timing->prescalerDiv == 0U || timing->prescalerDiv > 1024U)
		return CAN_INIT_TIMING;
	if (timing->propSeg == 0U || timing->propSeg > 64U)
		return CAN_INIT_TIMING;
	if (timing->phaseSeg1 == 0U || timing->phaseSeg1 > 32U)
		return CAN_INIT_TIMING;
	if (timing->phaseSeg2 == 0U || timing->phaseSeg2 > 32U)
		return CAN_INIT_TIMING;
	if (timing->resyncJumpWidth == 0U || timing->resyncJumpWidth > timing->phaseSeg2)
		return CAN_INIT_TIMING;

	total = 32u * drv->initHwPar.canRamNum;
	uint16_t rx_count = total / 2;
	if (rx_count > CVM_CAN_RX_MB_MAX)
		rx_count = CVM_CAN_RX_MB_MAX;
	uint16_t tx_count = total - rx_count;
	if (tx_count > CVM_CAN_TX_MB_MAX)
		tx_count = CVM_CAN_TX_MB_MAX;
	if (cfg->tx_mailboxes != 0U)
		tx_count = cfg->tx_mailboxes;
	/*
	 * 一个 RAM 块可放 32 个邮箱。以 32 个邮箱为例：
	 *
	 *   MB0       MB1 ... MB15     MB16 ... MB31
	 *   接收全部   预留给滤波器      发送槽 0 ... 15
	 *
	 * 启动时只打开 MB0 接收，避免同一帧被多个邮箱重复接收。
	 * 配置滤波器后，每条规则占用一个接收邮箱。
	 */
	static FlexCanDrv_MsgCfgType mailboxes[2];
	memset(mailboxes, 0, sizeof(mailboxes));
	/* 清零后默认使用标准帧，ID 和掩码都为 0。 */
	mailboxes[0].msgBufLen = 1;
	mailboxes[0].msgType = FLEXCANDRV_MSGTYPE_RX;
	mailboxes[0].dlc = DLC_BYTE_8;
	mailboxes[0].intEnable = true;

	/* SDK 从 msgBufId 起连续配置 msgBufLen 个同属性发送邮箱。 */
	mailboxes[1].msgBufId = rx_count;
	mailboxes[1].msgBufLen = tx_count;
	mailboxes[1].msgType = FLEXCANDRV_MSGTYPE_TX;
	mailboxes[1].dlc = DLC_BYTE_8;
	controller.msgNum = 2;
	controller.msgCfg = mailboxes;

	FlexCanDrv_Configure(drv, &controller);

	/* 冻结后才能设置 EACEN，让滤波器也能区分帧格式和远程帧。 */
	if (can_freeze())
		return CAN_INIT_FREEZE;
	FlexCanReg_SetCtrl2Eacen(drv->flexCanReg, 1);
	if (can_unfreeze())
		return CAN_INIT_UNFREEZE;

	/* 硬件准备好以后，才允许收发和读取状态。 */
	dev.rx_count = (uint8_t) rx_count;
	dev.tx_base = (uint8_t) rx_count;
	dev.tx_count = (uint8_t) tx_count;

	NVIC_SetPriority(dev.irq_mb, priority);
	NVIC_SetPriority(dev.irq_ored, priority);
	NVIC_SetPriority(dev.irq_err, priority);
	return CAN_INIT_OK;
}

static int can_send_mb(uint8_t mb, uint32_t id, uint32_t ide,
	uint32_t rtr, uint16_t len, const uint8_t *data)
{
	FlexCanDrvType *drv = dev.drv;

	if (len > 8)
		return CAN_SEND_INVALID;/* 经典 CAN 最大 8 字节 */

	volatile uint32_t *words = can_mb_ptr(mb);
	uint32_t code = CVM_MB_CS_CODE(words[0]);/* 取 CODE 字段 */
	if ((code != CVM_MB_CS_CODE_INACTIVE) && (code != CVM_MB_CS_CODE_TX_INACTIVE))
		return CAN_SEND_BUSY;  /* 等待发送或正在取消，不能覆盖硬件仍控制的邮箱 */

	FlexCanDrv_ClearMsgObjFlag(drv, mb);
	FlexCanDrv_MsgCfgType mailbox;
	memset(&mailbox, 0, sizeof(mailbox));
	mailbox.msgBufId = mb;
	mailbox.msgBufLen = 1;
	mailbox.msgId = id & CAN_MSK_EID;
	mailbox.isExtMsgId = ide != 0;
	mailbox.msgType = FLEXCANDRV_MSGTYPE_TX;
	mailbox.dlc = (FlexCanDrv_DLCType) len;
	mailbox.isFd = false;
	mailbox.intEnable = false;
	mailbox.individualMask = 0;
	FlexCanDrv_CfgMsgObj(drv, &mailbox, mb);

	if (rtr)
		words[0] |= MESSAGE_BUFFER_CS_RTR_MASK;
	else
		words[0] &= ~MESSAGE_BUFFER_CS_RTR_MASK;

	FlexCanDrv_MsgObjType frame;
	memset(&frame, 0, sizeof(frame));
	frame.msgBufId = mb;
	memcpy(frame.data, data, len);
	FlexCanDrv_SetTxMsg(drv, &frame);    /* 先写数据 */
	/* 关键顺序：数据写完再写 CODE 启动发送。
	 * 反过来会出现"先启动、后填数据"的半帧上总线。 */
	/* 数据写完再写 CODE 启动发送。数据帧用 0xC，远程帧用 0xE。 */
	uint32_t start = CVM_MB_CS_CODE_TX_REQUEST;
	if (rtr)//远程帧
		start = CVM_MB_CS_CODE_TX_REMOTE;
	words[0] = (words[0] & ~MESSAGE_BUFFER_CS_CODE_MASK) | (start << MESSAGE_BUFFER_CS_CODE_SHIFT);
	return 0;/* CAN_SEND_OK：硬件已接管，不等于已上总线 */
}

static int can_send_slot(int slot, const can_msg_t *msg)
{
	if (!dev.tx_count)
		return CAN_SEND_ERROR;
	if (!msg || slot < 0 || slot >= dev.tx_count)
		return CAN_SEND_INVALID;
	if (msg->dlc > 8)
		return CAN_SEND_INVALID;
	if (msg->ide > 1 || msg->rtr > 1)
		return CAN_SEND_INVALID;
	if (msg->id & ~(CAN_MSK_EID | CAN_CID_IDE | CAN_CID_RTR))
		return CAN_SEND_INVALID;
	/* Remote transmit leaves the TX mailbox in RX EMPTY, which this driver
	 * does not recycle. No CVM0146 product uses RTR yet: reject it here. */
	if (msg->rtr || (msg->id & CAN_CID_RTR))
		return CAN_SEND_INVALID;

	/* 兼容旧命令把 IDE 放在 ID 高位的写法。 */
	uint32_t cid = msg->id & CAN_MSK_EID;
	uint32_t ide = msg->ide;
	if ((msg->id & CAN_CID_IDE) || (cid > CAN_MSK_SID))
		ide = 1;
	return can_send_mb((uint8_t)(dev.tx_base + slot), cid, ide, 0, msg->dlc, msg->data);
}

/*
 * 普通发送从槽 0 开始找空邮箱。只有忙才换下一个。
 *   忙 -> 试下一槽 -> 全忙则交给上层稍后重试
 *   成功或参数错误 -> 立即返回，避免重复提交
 */
static int can_send(const can_msg_t *msg)
{
	if (!dev.tx_count)
		return CAN_SEND_ERROR;
	for (int i = 0; i < dev.tx_count; ++i) {
		int result = can_send_slot(i, msg);
		if (result != CAN_SEND_BUSY)
			return result;
	}
	return CAN_SEND_BUSY;
}

static int can_recv(can_msg_t *msg, bool strict)
{
	FlexCanDrvType *drv = dev.drv;

	if (msg == NULL)
		return -1;

	for (int i = 0; i < dev.rx_count; ++i) {
		if (!FlexCanDrv_GetMsgObjFlag(drv, (uint8_t)i)) /* 这个邮箱没有新帧 */
			continue;

		volatile uint32_t *words = can_mb_ptr((uint8_t)i);
		uint32_t cs = words[0];
		uint32_t code = CVM_MB_CS_CODE(cs);
		if (code & 0x1)
			continue; /* CODE 最低位为 1 表示硬件仍在更新，先看下一个邮箱 */

		FlexCanDrv_ClearMsgObjFlag(drv, (uint8_t)i); /* 先清标志再取数据 */

		FlexCanDrv_MsgObjType frame;
		memset(&frame, 0, sizeof(frame));
		frame.msgBufId = (uint8_t)i;
		FlexCanDrv_GetRxMsg(drv, &frame);

		/* 用取帧前的 CODE 记录覆盖，不重读邮箱或 ESR1。 */
		if (code == CVM_MB_CS_CODE_RX_OVERRUN) {
			uint32_t irq_mask = __get_PRIMASK();
			__disable_irq();
			dev.err_events |= CAN_ERR_RX_OVERRUN;
			__set_PRIMASK(irq_mask);
			/* 升级不能跳过缺失帧。普通接收仍按原合同交付最新一帧。 */
			if (strict)
				return -2;
		}

		memset(msg, 0, sizeof(*msg));
		msg->id = frame.msgId;
		msg->ide = (cs & MESSAGE_BUFFER_CS_IDE_MASK) != 0;
		msg->rtr = (cs & MESSAGE_BUFFER_CS_RTR_MASK) != 0;
		msg->dlc = 8;
		if (frame.dlc < 8)
			msg->dlc = (uint8_t)frame.dlc;
		memcpy(msg->data, frame.data, msg->dlc);
		return 0;
	}
	return -1;
}

/**
 * @brief Poll one RX frame only when no receive callback owns the mailboxes.
 * @param[out] msg Frame destination; unchanged on failure.
 * @return 0 on reception, -1 if unavailable, empty or callback-owned.
 */
static int can_poll_recv(can_msg_t *msg)
{
	if (!dev.rx_count || dev.on_rx != NULL)
		return -1;
	return can_recv(msg, false);
}

/* A failed filter change can leave the controller frozen: stop publishing
 * this port as ready and drop its callbacks until can_init() succeeds again. */
static void can_mark_unavailable(void)
{
	NVIC_DisableIRQ(dev.irq_mb);
	NVIC_DisableIRQ(dev.irq_ored);
	NVIC_DisableIRQ(dev.irq_err);
	NVIC_ClearPendingIRQ(dev.irq_mb);
	NVIC_ClearPendingIRQ(dev.irq_ored);
	NVIC_ClearPendingIRQ(dev.irq_err);
	dev.rx_count = 0;
	dev.tx_count = 0;
	dev.tx_base = 0;
	dev.on_rx = NULL;
	dev.on_err = NULL;
}

/* 仅内部允许零条规则，表示清空所有接收邮箱，保留发送邮箱。 */
static int can_apply_filters(const can_filter_t *filter, int count)
{
	if (!dev.rx_count || dev.on_rx != NULL || count < 0 || count > dev.rx_count)
		return -1;
	if (count > 0 && filter == NULL)
		return -1;

	if (can_freeze()) {
		can_mark_unavailable();
		return -1;
	}

	/* 先关闭旧的接收邮箱并清掉标志，再装入新规则。 */
	for (int i = 0; i < dev.rx_count; ++i) {
		volatile uint32_t *words = can_mb_ptr((uint8_t)i);
		words[0] &= ~MESSAGE_BUFFER_CS_CODE_MASK;
		FlexCanDrv_ClearMsgObjFlag(dev.drv, (uint8_t)i);
	}

	for (int i = 0; i < count; ++i) {
		uint32_t cid = filter[i].cid & CAN_MSK_EID;
		uint32_t id_mask = filter[i].msk & CAN_MSK_EID;
		bool extended = (filter[i].cid & CAN_CID_IDE) != 0;
		if (cid > CAN_MSK_SID || id_mask > CAN_MSK_SID)
			extended = true;

		/*
		 * 硬件滤波掩码，1 表示这一位必须匹配。
		 *
		 * 位号       31    30    29    28 ... 18    17 ... 0
		 * 标准帧    [RTR] [IDE] [保留] [11 位 ID]    [不用]
		 * 扩展帧    [RTR] [IDE] [保留] [------ 29 位 ID ------]
		 *
		 * 只移动标准帧的掩码，0x7FF 左移 18 位得到 0x1FFC0000。
		 * 实际 ID 仍按原值交给 SDK。
		 */
		uint32_t mask = id_mask;
		if (!extended)
			mask = id_mask << 18;
		if (filter[i].msk & CAN_MSK_RTR)
			mask |= 1u << 31;
		if (filter[i].msk & CAN_MSK_IDE)
			mask |= 1u << 30;

		FlexCanDrv_MsgCfgType mailbox;
		memset(&mailbox, 0, sizeof(mailbox));
		mailbox.msgBufId = (uint16_t)i;
		mailbox.msgBufLen = 1;
		mailbox.msgId = cid;
		mailbox.isExtMsgId = extended;
		mailbox.msgType = FLEXCANDRV_MSGTYPE_RX;
		mailbox.dlc = DLC_BYTE_8;
		mailbox.isFd = false;
		mailbox.intEnable = true;
		mailbox.individualMask = mask;
		FlexCanDrv_CfgMsgObj(dev.drv, &mailbox, (uint8_t)i);

		/* RTR 在控制字里，需要单独设置。 */
		if (filter[i].msk & CAN_MSK_RTR) {
			volatile uint32_t *words = can_mb_ptr((uint8_t)i);
			if (filter[i].cid & CAN_CID_RTR)
				words[0] |= MESSAGE_BUFFER_CS_RTR_MASK;
			else
				words[0] &= ~MESSAGE_BUFFER_CS_RTR_MASK;
		}
	}

	if (can_unfreeze()) {
		can_mark_unavailable();
		return -1;
	}
	return 0;
}

static int can_filter(const can_filter_t *filter, int count)
{
	static const can_filter_t accept_all = { .cid = 0, .msk = 0 };

	/* 保留原接口约定，零条规则恢复全接收。 */
	if (count == 0)
		return can_apply_filters(&accept_all, 1);
	return can_apply_filters(filter, count);
}

static int can_disable_rx(void)
{
	return can_apply_filters(NULL, 0);
}

static uint16_t can_err_events(const FlexCanDrv_ErrStatusType *errors)
{
	uint16_t events = 0;
	if (errors->bit1Err) events |= CAN_ERR_BIT1;
	if (errors->bit0Err) events |= CAN_ERR_BIT0;
	if (errors->ackErr) events |= CAN_ERR_ACK;
	if (errors->crcErr) events |= CAN_ERR_CRC;
	if (errors->formErr) events |= CAN_ERR_FORM;
	if (errors->stuffErr) events |= CAN_ERR_STUFF;
	if (errors->txWarning) events |= CAN_ERR_TX_WARN;
	if (errors->rxWarning) events |= CAN_ERR_RX_WARN;
	if (errors->busOffInt) events |= CAN_ERR_BUS_OFF;
	if (errors->busOffDoneInt) events |= CAN_ERR_BUS_OFF_DONE;
	if (errors->errOvr) events |= CAN_ERR_OVERFLOW;
	return events;
}

/** @brief Build the W1C mask from sampled classic-CAN interrupt flags only. */
static uint32_t can_error_ack_mask(const FlexCanDrv_ErrStatusType *errors)
{
	uint32_t mask = 0;

	if (errors->busOffInt) mask |= FLEXCANDRV_ESR_STATUS_BOFFINT_MASK;
	if (errors->busOffDoneInt) mask |= FLEXCANDRV_ESR_STATUS_BOFFDONEINT_MASK;
	if (errors->errInt) mask |= FLEXCANDRV_ESR_STATUS_ERRINT_MASK;
	if (errors->errOvr) mask |= FLEXCANDRV_ESR_STATUS_ERROVR_MASK;
	if (errors->txWarnintInt) mask |= FLEXCANDRV_ESR_STATUS_TWRNINT_MASK;
	if (errors->rxWarningInt) mask |= FLEXCANDRV_ESR_STATUS_RWRNINT_MASK;
	return mask;
}

/**
 * @brief Count one pending Bus-Off latch once and acknowledge only selected flags.
 * @param errors ESR1 snapshot taken in the same critical section.
 * @param mask   Observed W1C flags owned by this caller; zero leaves the IRQ pending.
 */
static void can_record_errors(const FlexCanDrv_ErrStatusType *errors, uint32_t mask)
{
	if (errors->busOffInt && !dev.bus_off_reported) {
		++dev.bus_off_generation;
		dev.bus_off_reported = true;
	}
	if (mask != 0U)
		FlexCanDrv_ClearErrStatusFlag(dev.drv, mask);
	if ((mask & FLEXCANDRV_ESR_STATUS_BOFFINT_MASK) != 0U)
		dev.bus_off_reported = false;
}

/* Build one status snapshot from the already sampled ESR1 flags. */
static void can_fill_status(const FlexCanDrv_ErrStatusType *errors,
	uint16_t events, can_status_t *status)
{
	memset(status, 0, sizeof(*status));
	status->state = (can_node_state_t) errors->fltConfSts;
	status->tec = FlexCanReg_GetEcrTxerrcnt(dev.drv->flexCanReg);
	status->rec = FlexCanReg_GetEcrRxerrcnt(dev.drv->flexCanReg);
	status->events = events;
	status->bus_off_generation = dev.bus_off_generation;
}

static int can_status(can_status_t *status)
{
	FlexCanDrv_ErrStatusType errors;
	uint32_t irq_mask;
	uint32_t mask = 0;
	uint16_t observed;

	if (!status || !dev.rx_count)
		return -1;

	memset(&errors, 0, sizeof(errors));
	irq_mask = __get_PRIMASK();
	__disable_irq();
	FlexCanDrv_GetErrorStatusFlag(dev.drv, &errors);
	/* A subscribed ISR owns the acknowledgement, even after a diagnostic poll. */
	if (!dev.on_err && errors.busOffInt)
		mask = FLEXCANDRV_ESR_STATUS_BOFFINT_MASK;
	can_record_errors(&errors, mask);
	observed = can_err_events(&errors);
	dev.err_events |= observed;
	/* Reading ESR1 clears protocol-error details, not their interrupt request. */
	if (errors.errInt && observed != 0U) {
		if (dev.on_err != NULL)
			dev.err_notify_pending = true;
	}
	can_fill_status(&errors, dev.err_events, status);
	__set_PRIMASK(irq_mask);
	return 0;
}

static void can_rx_isr(void)
{
	can_msg_t msg;   /* 栈上局部帧 */
	/* 邮箱 → 临时报文 → 回调。每轮读一帧立刻回调，
	 * 回调返回前数据有效；CanIf 必须在这期间复制走。 */
	while (dev.on_rx) {
		if (can_recv(&msg, false) != 0)
			break;
		dev.on_rx(dev.bus, &msg);
	}
}

static void can_err_isr(void)
{
	FlexCanDrv_ErrStatusType errors;
	can_status_t status;
	uint32_t irq_mask;
	uint32_t clear_mask;
	uint16_t new_events;
	can_err_handler_t notify = NULL;

	memset(&errors, 0, sizeof(errors));
	irq_mask = __get_PRIMASK();
	__disable_irq();
	FlexCanDrv_GetErrorStatusFlag(dev.drv, &errors);
	new_events = can_err_events(&errors);
	clear_mask = can_error_ack_mask(&errors);
	can_record_errors(&errors, clear_mask);
	dev.err_events |= new_events;
	if (new_events != 0U || dev.err_notify_pending)
		notify = dev.on_err;
	dev.err_notify_pending = false;
	if (notify)
		can_fill_status(&errors, dev.err_events, &status);
	__set_PRIMASK(irq_mask);

	if (notify != NULL)
		notify(dev.bus, &status);
}

static void can_set_rx_irq(void)
{
	if (dev.on_rx) {
		NVIC_ClearPendingIRQ(dev.irq_mb);
		NVIC_EnableIRQ(dev.irq_mb);
	}
	else {
		NVIC_DisableIRQ(dev.irq_mb);
	}
}

#if CONFIG_CAN_MANAGED == 1 && CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
/* 冻结应答后硬件不再生产新帧。只读标志，不清除未消费的 RX。 */
static int frozen_idle(void)
{
	FlexCanRegType *reg = dev.drv->flexCanReg;

	if (!dev.rx_count || !dev.tx_count)
		return -1;
	if (!FlexCanReg_GetFreezeAck(reg) || !FlexCanReg_GetNotReadyFlag(reg))
		return -1;
	for (unsigned i = 0; i < dev.rx_count; ++i) {
		if (FlexCanDrv_GetMsgObjFlag(dev.drv, (uint8_t)i))
			return 1;
	}
	for (unsigned i = 0; i < dev.tx_count; ++i) {
		volatile uint32_t *words = can_mb_ptr((uint8_t)(dev.tx_base + i));
		uint32_t code = CVM_MB_CS_CODE(words[0]);
		if (code != CVM_MB_CS_CODE_INACTIVE && code != CVM_MB_CS_CODE_TX_INACTIVE)
			return 1;
	}
	return 0;
}
#endif

/* 分支可以直接返回，外层 can_ioctl 统一执行 va_end。 */
static int handle_ioctl(int cmd, va_list args)
{
	switch (cmd) {
	case CAN_IOCTL_FLUSH_TX0:
	case CAN_IOCTL_FLUSH_TX1:
	case CAN_IOCTL_FLUSH_TX2:
		return can_flush_tx(cmd - CAN_IOCTL_FLUSH_TX0);
	case CAN_IOCTL_FLUSH_TX:
		return can_flush_tx(-1);

	case CAN_IOCTL_FLUSH_RX:
	case CAN_IOCTL_FLUSH_RX0:
		return can_flush_rx();

	case CAN_IOCTL_TX0:
	case CAN_IOCTL_TX1:
	case CAN_IOCTL_TX2: {
			const can_msg_t *msg = va_arg(args, const can_msg_t *);
			return can_send_slot(cmd - CAN_IOCTL_TX0, msg);
		}

	case CAN_IOCTL_RX0_STRICT: {
			can_msg_t *msg = va_arg(args, can_msg_t *);
			if (msg == NULL || !dev.rx_count || dev.on_rx != NULL)
				return -2;
			return can_recv(msg, true);
		}

	case CAN_IOCTL_DISCARD_PENDING_RX:
		return can_discard_pending_rx();

	case CAN_IOCTL_DROP_BEFORE_TX0:
		return can_drop_before_tx0();

	case CAN_IOCTL_RX0: {
			can_msg_t *msg = va_arg(args, can_msg_t *);
			return can_poll_recv(msg);
		}

	case CAN_IOCTL_FILT_RX0: {
			const can_filter_t *filter = va_arg(args, const can_filter_t *);
			int count = va_arg(args, int);
			return can_filter(filter, count);
		}

	case CAN_IOCTL_ISR_RX0: {
			can_rx_handler_t handler = va_arg(args, can_rx_handler_t);
			if (handler && !dev.rx_count)
				return -1;
			dev.on_rx = handler;
			can_set_rx_irq();
			return 0;
		}

	case CAN_IOCTL_ISR_ERR: {
			can_err_handler_t handler = va_arg(args, can_err_handler_t);
			if (handler && !dev.rx_count)
				return -1;
			uint32_t irq_mask = __get_PRIMASK();
			__disable_irq();
			if (dev.on_err != handler)
				dev.err_notify_pending = false;
			dev.on_err = handler;
			__set_PRIMASK(irq_mask);
			if (dev.on_err) {
				NVIC_ClearPendingIRQ(dev.irq_ored);
				NVIC_ClearPendingIRQ(dev.irq_err);
				NVIC_EnableIRQ(dev.irq_ored);
				NVIC_EnableIRQ(dev.irq_err);
			}
			else {
				NVIC_DisableIRQ(dev.irq_ored);
				NVIC_DisableIRQ(dev.irq_err);
			}
			return 0;
		}

#if CONFIG_CAN_MANAGED == 1 && CONFIG_EVB_BODY_DEMO_NM_PROBE == 1
	case CAN_IOCTL_FREEZE_IDLE:
		if (!dev.rx_count)
			return -1;
		if (can_freeze() != 0)
			return -1;
		return frozen_idle();
	case CAN_IOCTL_CHECK_FROZEN:
		return frozen_idle();
	case CAN_IOCTL_RESUME:
		if (!dev.rx_count)
			return -1;
		if (can_unfreeze() != 0)
			return -1;
		/* 冻结应答撤销后仍须等控制器就绪，超时交给板级隔离。 */
		for (unsigned retry = 0; retry < 100000U; ++retry) {
			if (!FlexCanReg_GetNotReadyFlag(dev.drv->flexCanReg))
				return 0;
		}
		return -1;
#endif
	case CAN_IOCTL_CLEAR_ERR: {
			FlexCanDrv_ErrStatusType errors = {0};
			uint32_t irq_mask;

			if (!dev.rx_count)
				return -1;
			irq_mask = __get_PRIMASK();
			__disable_irq();
			FlexCanDrv_GetErrorStatusFlag(dev.drv, &errors);
			can_record_errors(&errors, can_error_ack_mask(&errors));
			dev.err_events = 0;
			dev.err_notify_pending = false;
			__set_PRIMASK(irq_mask);
			return 0;
		}

	default:
		return -1;
	}
}

void CAN0_ORed_0_15_MB_Handler(void)
{
	can_rx_isr();
}

void CAN0_ORed_Handler(void)
{
	can_err_isr();
}

void CAN0_Error_Handler(void)
{
	can_err_isr();
}

static int can_ioctl(int cmd, ...)
{
	va_list args;
	va_start(args, cmd);
	int result = handle_ioctl(cmd, args);
	va_end(args);
	return result;
}

const can_bus_t can0 = {
	.init = can_init,
	.send = can_send,
	.recv = can_poll_recv,
	.filt = can_filter,
	.disable_rx = can_disable_rx,
	.ioctl = can_ioctl,
	.regs = CAN0,
	.status = can_status,
};
