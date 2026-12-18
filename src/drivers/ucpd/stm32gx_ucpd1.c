/**
 *  2022-12-08 initial version by miaofng
 *  refer to cros-ec ucpd design
 */

#include "ulp/sys.h"
#include "intrinsics.h"
#include "stm32g0xx.h"
#include "stm32g0xx_ll_system.h"
#include "stm32g0xx_ll_ucpd.h"
#include "stm32g0xx_ll_bus.h"
#include "ulp/ucpd.h"
#include <stdarg.h>
#include <string.h>

#define UCPDx UCPD1
#define DMAx DMA1

#if CONFIG_STM32G0B1xx == 1
#define UCPDx_IRQn  USB_UCPD1_2_IRQn
#else
#define UCPDx_IRQn  UCPD1_2_IRQn
#endif

static int dma_ch_tx = -1;
static int dma_ch_rx = -1;

#define RX_FIFO_SZ CONFIG_UCPD1_RXFIFO_SZ
static uint8_t ucpd_fifo_rx[RX_FIFO_SZ];

static ucpd_isr_rx_handle_t ucpd_isr_on_rx;
static void ucpd_SetupTxDMA(void *p, int n);
static void ucpd_SetupRxDMA(void *p, int n);
int ucpd_set_cc(enum ucpd_pull cc_pull);

static int ucpd_init(const void *cfg)
{
	LL_UCPD_InitTypeDef settings;

	/* PWR register access (for disabling dead battery feature) */
	LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_PWR);
	LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_CRC);
	LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_DMA1);

	/* Initialize usbpd */
	LL_UCPD_StructInit(&settings);
	(void) LL_UCPD_Init(UCPDx, &settings);

	if(dma_ch_tx < 0) {
		dma_ch_tx = sys_resource_malloc("DMA1", "UCPD1_TX");
		sys_assert(dma_ch_tx >= 0);
	}

	ucpd_SetupTxDMA(NULL, 0);
	LL_UCPD_TxDMAEnable(UCPDx);

	if(dma_ch_rx < 0) {
		dma_ch_rx = sys_resource_malloc("DMA1", "UCPD1_RX");
		sys_assert(dma_ch_rx >= 0);
	}

	ucpd_SetupRxDMA(ucpd_fifo_rx, RX_FIFO_SZ);
	LL_UCPD_RxDMAEnable(UCPDx);

	LL_UCPD_SetRxOrderSet(UCPDx,
		LL_UCPD_ORDERSET_SOP | LL_UCPD_ORDERSET_SOP1 | LL_UCPD_ORDERSET_SOP2 |
		LL_UCPD_ORDERSET_CABLERST | LL_UCPD_ORDERSET_HARDRST
	);

	/* Enable USBPD IP */
	LL_UCPD_Enable(UCPDx);
	//LL_UCPD_SetccEnable(UCPDx, LL_UCPD_CCENABLE_NONE);
	//LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD1_STROBE);
	ucpd_set_cc(UCPD_PULL_OPEN);

	//note: stm32g do not support sub priority
	NVIC_EnableIRQ(UCPDx_IRQn);
	NVIC_SetPriority(UCPDx_IRQn, SYS_PRIORITY_DEF);
	UCPDx->IMR |= \
		UCPD_IMR_TYPECEVT1IE | \
		UCPD_IMR_TYPECEVT2IE | \
		UCPD_IMR_RXORDDETIE | \
		UCPD_IMR_RXHRSTDETIE | \
		UCPD_IMR_RXOVRIE | \
		UCPD_IMR_RXMSGENDIE;

	return 0;
}

static int ucpd_get_cc(enum ucpd_voltage_status *cc1,
	enum ucpd_voltage_status *cc2) {
	int vstate_cc1;
	int vstate_cc2;
	int anamode_is_sink;
	uint32_t sr;

	/*
	 * cc_voltage_status is determined from vstate_cc bit field in the
	 * status register. The meaning of the value vstate_cc depends on
	 * current value of ANAMODE.
	 *
	 * vstate_cc maps directly to cc_state from tcpci spec when ANAMODE=1(sink),
	 * but needs to be modified slightly for case ANAMODE=0(src).
	 *
	 * If presenting Rp (source), then need to to a circular shift of
	 * vstate_ccx value:
	 *     vstate_cc | cc_state
	 *     ------------------
	 *        0     ->    1
	 *        1     ->    2
	 *        2     ->    0
	 *
	 * in case of sink:
	 * 5.1K *  80uA+/-20% = 0.4V(0.32-0.48) @RP_USB
	 * 5.1K * 180uA+/-08% = 0.9V(0.84-0.99) @RP_1A5
	 * 5.1K * 330uA+/-08% = 1.6V(1.54-1.81) @RP_3A0
	 */

	/* Get vstate_ccx values and power role */
	sr = UCPDx->SR;

	/* Get Rp or Rd active */
	anamode_is_sink = !!LL_UCPD_GetRole(UCPDx);
	vstate_cc1 = (sr & UCPD_SR_TYPEC_VSTATE_CC1) >>
		UCPD_SR_TYPEC_VSTATE_CC1_Pos;
	vstate_cc2 = (sr & UCPD_SR_TYPEC_VSTATE_CC2) >>
		UCPD_SR_TYPEC_VSTATE_CC2_Pos;

	if (anamode_is_sink) {
		#define UCPD_SR_VSTATE_RA 0
		if (vstate_cc1 != UCPD_SR_VSTATE_RA)
			vstate_cc1 += 4;
		if (vstate_cc2 != UCPD_SR_VSTATE_RA)
			vstate_cc2 += 4;
	} else {
		/* Do circular shift*/
		#define UCPD_SR_VSTATE_OPEN 3
		if (vstate_cc1 != UCPD_SR_VSTATE_OPEN)
			vstate_cc1 = (vstate_cc1 + 1) % 3;
		if (vstate_cc2 != UCPD_SR_VSTATE_OPEN)
			vstate_cc2 = (vstate_cc2 + 1) % 3;
	}

	*cc1 = (enum ucpd_voltage_status)vstate_cc1;
	*cc2 = (enum ucpd_voltage_status)vstate_cc2;
	return 0;
}

int ucpd_set_cc(enum ucpd_pull cc_pull)
{
	int ecode = 0;
	uint32_t cr = UCPDx->CR;

	/* Disconnect both pull from both CC lines for R_open case
	This bitfield enables CC1 and CC2 line analog PHYs(pull-ups and
	pull-downs) according to ANAMODE and ANASUBMODE[1:0] settings*/
	cr &= ~UCPD_CR_CCENABLE;

	switch(cc_pull) {
	case UCPD_PULL_RD: //sink
		/* Set ANAMODE if cc_pull is Rd */
		cr |= UCPD_CR_ANAMODE;
		cr |= UCPD_CR_CCENABLE; //enable both cc phy
		break;
#if CONFIG_UCPD_WITH_SRC == 1
	case UCPD_PULL_RP: //src
		/* Clear ANAMODE if cc_pull is Rp */
		cr &= ~UCPD_CR_ANAMODE;
		cr |= ucpd_get_cc_enable_mask(port);
		break;
#endif
	case UCPD_PULL_OPEN:
		break;
	default:
		ecode = -1;
	}

	if(!ecode) {
		UCPDx->CR = cr;
		LL_SYSCFG_DisableDBATT(LL_SYSCFG_UCPD1_STROBE);
	}
	return ecode;
}

static int ucpd_set_polarity(enum ucpd_polarity polarity)
{
	/*
	 * Polarity impacts the PHYCCSEL, CCENABLE, and CCxTCDIS fields. This
	 * function is called when polarity is updated at TCPM layer. STM32Gx
	 * only supports UCPD_POLARITY_CC1 or UCPD_POLARITY_CC2 and this is stored in the
	 * PHYCCSEL bit in the CR register.
	 */
	int ecode = 0;
	switch(polarity) {
	case UCPD_POLARITY_CC1:
		UCPDx->CR &= ~UCPD_CR_PHYCCSEL;
		break;
	case UCPD_POLARITY_CC2:
		UCPDx->CR |= UCPD_CR_PHYCCSEL;
		break;
	default:
		ecode = -1;
	}

	if(!ecode) {
		LL_UCPD_RxEnable(UCPDx);
	}
	return ecode;
}

int ucpd_set_rx_enable(int enable)
{
	if(enable) LL_UCPD_RxEnable(UCPDx);
	else LL_UCPD_RxDisable(UCPDx);
	return 0;
}

int ucpd_send(enum ucpd_msg_type type, const void *data, int size)
{
	int ecode = 0;
	int hwrst = 0;

	LL_UCPD_ClearFlag_TxMSGSENT(UCPDx);
	switch(type) {
	case UCPD_MSG_HARD_RESET:
		LL_UCPD_ClearFlag_TxHRSTSENT(UCPDx);
		LL_UCPD_SendHardReset(UCPDx);
		hwrst = 1;
		break;
	case UCPD_MSG_SOP:
		LL_UCPD_WriteTxOrderSet(UCPDx, LL_UCPD_ORDERED_SET_SOP);
		LL_UCPD_SetTxMode(UCPDx, LL_UCPD_TXMODE_NORMAL);
		break;
	case UCPD_MSG_SOP1:
		LL_UCPD_WriteTxOrderSet(UCPDx, LL_UCPD_ORDERED_SET_SOP1);
		LL_UCPD_SetTxMode(UCPDx, LL_UCPD_TXMODE_NORMAL);
		break;
	case UCPD_MSG_SOP2:
		LL_UCPD_WriteTxOrderSet(UCPDx, LL_UCPD_ORDERED_SET_SOP2);
		LL_UCPD_SetTxMode(UCPDx, LL_UCPD_TXMODE_NORMAL);
		break;
	case UCPD_MSG_CABLE_RESET:
		LL_UCPD_SetTxMode(UCPDx, LL_UCPD_TXMODE_CABLE_RESET);
		size = 0;
		break;
	case UCPD_MSG_BIST_MODE_2:
		LL_UCPD_SetTxMode(UCPDx, LL_UCPD_TXMODE_BIST_CARRIER2);
		size = 0;
	default:
		ecode = -1;
	}

	if(!ecode && !hwrst) {
		if(size > 0) {
			LL_DMA_DisableChannel(DMAx, dma_ch_tx);
			LL_DMA_SetMemoryAddress(DMAx, dma_ch_tx, (uint32_t)data);
			LL_DMA_SetDataLength(DMAx, dma_ch_tx, size);
			LL_DMA_EnableChannel(DMAx, dma_ch_tx);
		}

		LL_UCPD_WriteTxPaySize(UCPDx, size);
		LL_UCPD_SendMessage(UCPDx);
	}
	return ecode;
}

#if CONFIG_UCPD_WITH_SRC == 1
int ucpd_select_rp_value(enum ucpd_rp_value rp)
{
	uint32_t cr = UCPDx->CR;

	/*
	 * set ANASUBMODE to match desired Rp. TCPM layer has a valid
	 * range of 0, 1, or 2. This range maps to 1, 2, or 3 in ucpd for
	 * ANASUBMODE(0=Disabled).
	 */
	#define UCPD_ANASUB_TO_RP(r) ((r - 1) & 0x3)
	#define UCPD_RP_TO_ANASUB(r) ((r + 1) & 0x3)
	cr &= ~UCPD_CR_ANASUBMODE;
	cr |= UCPD_RP_TO_ANASUB(rp) << UCPD_CR_ANASUBMODE_Pos;

	UCPDx->CR = cr;
	return 0;
}
#endif

static void ucpd_SetupTxDMA(void *p, int n)
{
	LL_DMA_InitTypeDef DMA_InitStructure;

	LL_DMA_DisableChannel(DMAx, dma_ch_tx);
	LL_DMA_DeInit(DMAx, dma_ch_tx);

	LL_DMA_StructInit(&DMA_InitStructure);
	DMA_InitStructure.Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH;
	DMA_InitStructure.Mode = LL_DMA_MODE_NORMAL;
	DMA_InitStructure.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
	DMA_InitStructure.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
	DMA_InitStructure.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE;
	DMA_InitStructure.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE;
	DMA_InitStructure.Priority = LL_DMA_PRIORITY_MEDIUM;

	DMA_InitStructure.PeriphRequest = LL_DMAMUX_REQ_UCPD1_TX;
	DMA_InitStructure.PeriphOrM2MSrcAddress = (int)(&UCPDx->TXDR);
	DMA_InitStructure.MemoryOrM2MDstAddress = (uint32_t)p;
	DMA_InitStructure.NbData = n;

	LL_DMA_Init(DMAx, dma_ch_tx, &DMA_InitStructure);
	LL_DMA_EnableChannel(DMAx, dma_ch_tx);
}

static void ucpd_SetupRxDMA(void *p, int n)
{
	LL_DMA_InitTypeDef DMA_InitStructure;

	LL_DMA_DisableChannel(DMAx, dma_ch_rx);
	LL_DMA_DeInit(DMAx, dma_ch_rx);

	LL_DMA_StructInit(&DMA_InitStructure);
	DMA_InitStructure.Direction = LL_DMA_DIRECTION_PERIPH_TO_MEMORY;
	DMA_InitStructure.Mode = LL_DMA_MODE_NORMAL;
	DMA_InitStructure.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
	DMA_InitStructure.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
	DMA_InitStructure.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE;
	DMA_InitStructure.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE;
	DMA_InitStructure.Priority = LL_DMA_PRIORITY_HIGH;

	DMA_InitStructure.PeriphRequest = LL_DMAMUX_REQ_UCPD1_RX;
	DMA_InitStructure.PeriphOrM2MSrcAddress = (int)(&UCPDx->RXDR);
	DMA_InitStructure.MemoryOrM2MDstAddress = (uint32_t)p;
	DMA_InitStructure.NbData = n;

	LL_DMA_Init(DMAx, dma_ch_rx, &DMA_InitStructure);
	LL_DMA_EnableChannel(DMAx, dma_ch_rx);
}

static int ucpd_ioctl(int cmd, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, cmd);

	switch(cmd) {
	case UCPD_IOCTL_ISR_RX:
		ucpd_isr_on_rx = va_arg(args, ucpd_isr_rx_handle_t);
		break;
	case UCPD_IOCTL_TX_IS_BUSY:
		{
			int *ecode = va_arg(args, int *);
			uint32_t sr = LL_UCPD_ReadReg(UCPDx, SR);
			sys_verify(sr & (UCPD_SR_TXMSGSENT | UCPD_SR_TXMSGABT));
			*ecode = (sr & UCPD_SR_TXMSGABT) ? -1 : 0;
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

const ucpd_bus_t ucpd1 = {
	.init  = ucpd_init,
	.send  = ucpd_send,
	.ioctl = ucpd_ioctl,

	.get_cc = ucpd_get_cc,
	.set_cc = ucpd_set_cc,

	.set_polarity   = ucpd_set_polarity,
	.set_rx_enable  = ucpd_set_rx_enable,

#if CONFIG_UCPD_WITH_SRC == 1
	.select_rp_value = ucpd_select_rp_value,
#endif
};

void UCPD1_IRQHandler(void)
{
	int overflow = 0;
	uint32_t sr = LL_UCPD_ReadReg(UCPDx, SR);

	if(sr & UCPD_SR_TYPECEVT1) {
		LL_UCPD_ClearFlag_TypeCEventCC1(UCPDx);
		if(ucpd_isr_on_rx) {
			ucpd_isr_on_rx(&ucpd1, UCPD_MSG_CC1EVT,
				NULL, 0
			);
		}
	}

	if(sr & UCPD_SR_TYPECEVT2) {
		LL_UCPD_ClearFlag_TypeCEventCC2(UCPDx);
		if(ucpd_isr_on_rx) {
			ucpd_isr_on_rx(&ucpd1, UCPD_MSG_CC2EVT,
				NULL, 0
			);
		}
	}

	if(sr & UCPD_SR_RXORDDET) {
		/*not needed so stack will not enabled this interrupt */
       LL_UCPD_ClearFlag_RxOrderSet(UCPDx);
	}

	if(sr & UCPD_SR_RXHRSTDET) {
		/* receive an hardreset message */
		LL_UCPD_ClearFlag_RxHRST(UCPDx);
		if(ucpd_isr_on_rx) {
			ucpd_isr_on_rx(&ucpd1, UCPD_MSG_HARD_RESET,
				NULL, 0
			);
		}
	}

	if(sr & UCPD_SR_RXOVR) {
		/* nothing to do the message will be discarded and the port partner retry the send */
		LL_UCPD_ClearFlag_RxOvr(UCPDx);
		overflow = 1;
	}

	/* check RXMSGEND an Rx message has been received */
	if(sr & UCPD_SR_RXMSGEND) {
		uint32_t orderset = LL_UCPD_ReadRxOrderSet(UCPDx);
		LL_UCPD_ClearFlag_RxMsgEnd(UCPDx);
		if(((sr & UCPD_SR_RXERR) == 0) && (overflow == 0)) {
			/*rx message has been received without error*/
			if(ucpd_isr_on_rx) {
				uint16_t size = UCPDx->RX_PAYSZ;
				ucpd_isr_on_rx(&ucpd1, (enum ucpd_msg_type) orderset,
					ucpd_fifo_rx, size
				);
			}
		}

		/* ready for next transaction */
		LL_DMA_DisableChannel(DMAx, dma_ch_rx);
		LL_DMA_SetMemoryAddress(DMAx, dma_ch_rx, (uint32_t) ucpd_fifo_rx);
		LL_DMA_SetDataLength(DMAx, dma_ch_rx, RX_FIFO_SZ);
		LL_DMA_EnableChannel(DMAx, dma_ch_rx);
	}
}
