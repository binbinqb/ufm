/*
 * 	miaofng@2009 initial version
 *	miaofng@2010 update to new api format
 *  miaofng@2019 port to stm32l431
 *  miaofng@2020-01-12 port to hc32f030
 *  miaofng@2021-12-07 port to hc32f460
 *  - do not support lin bus!!!
 *  - do not has hw fifo
 *
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "ulp/gpio.h"
#include "hc32_ddl.h"
#include <stdarg.h>

#define uart M4_USART1
#define uart_ch uart
#define dma M4_DMA1
#define dma_ch_tx DmaCh1
#define dma_ch_rx DmaCh0

/*
why we need tx fifo?
- send too slow? increase the uart speed to 921600 ...
- send in isr(such as in lin_recv_isr)?

            RX      TX
LIN         INT     INT(for byte by byte process purpose)
4800BPS     DMA     FIFO(10byte = 20.8mS!!!)
115200      DMA     POLL(10byte = 0.86mS)
921600      DMA     POLL(10byte = 0.11mS)
*/

//tx support poll or dma
#define TX_FIFO_SZ CONFIG_UART1_TXFIFO_SZ
#if TX_FIFO_SZ > 0
#define ENABLE_TX_DMA 1
	#define TX_FIFO_SZ CONFIG_UART1_TXFIFO_SZ
	static uint8_t uart_fifo_tx[TX_FIFO_SZ];
	static volatile uint8_t uart_tx_dma_sending = 0;
	static volatile uint16_t uart_fifo_tw; //idx to write
	static volatile uint16_t uart_fifo_tr; //idx to read(by ISR)
	static void uart_SetupTxDMA(void *p, int n);
	static void uart_tx_dma_update(void);
#endif


//rx support poll or DMA
#define RX_FIFO_SZ CONFIG_UART1_RXFIFO_SZ
#if RX_FIFO_SZ > 0
#define ENABLE_RX_DMA 1
#define RX_FIFO_SZ CONFIG_UART1_RXFIFO_SZ
static char uart_fifo_rx[RX_FIFO_SZ];
static short uart_fifo_rn;
static void uart_SetupRxDMA(void *p, int n);
#else
//rx without fifo & dma??? my god, u must want to use int method
#define ENABLE_RX_INT 1
#endif

/* func group 1
GPIO_DECLARE_AF32(GPIO_AFPP, PA09, UART1_TXD)
GPIO_DECLARE_AF33(GPIO_AFIN, PA10, UART1_RXD)
*/

static void *uart_priv_data;
#if ENABLE_RX_INT == 1
static uart_isr_rx_t uart_rx_isr;

static IRQn_Type uart_rx_irqn;
static void UsartRxIrqCallback(void);
#endif

static int uart_Init(const uart_cfg_t *cfg)
{
	const stc_usart_uart_init_t stcInitCfg = {
		UsartIntClkCkNoOutput,
		UsartClkDiv_1,
		UsartDataBits8,
		UsartDataLsbFirst,
		UsartOneStopBit,
		UsartParityNone,
		UsartSampleBit8,
		UsartStartBitFallEdge,
		UsartRtsEnable,
	};

	PWC_Fcg1PeriphClockCmd(PWC_FCG1_PERIPH_USART1, Enable);
	USART_UART_Init(uart, &stcInitCfg);
	USART_SetBaudrate(uart, cfg->baud);

#ifdef ENABLE_TX_DMA
	PWC_Fcg0PeriphClockCmd(PWC_FCG0_PERIPH_DMA1 | PWC_FCG0_PERIPH_DMA2,Enable);
	PWC_Fcg0PeriphClockCmd(PWC_FCG0_PERIPH_AOS,Enable); //Automatic Operation System
	DMA_Cmd(dma, Enable);
	//uart_SetupTxDMA(uart_fifo_tx, 0);
	DMA_SetTriggerSrc(dma, dma_ch_tx, EVT_USART1_TI);
	uart_fifo_tw = 0;
	uart_fifo_tr = 0;
#endif

#ifdef ENABLE_RX_DMA
	PWC_Fcg0PeriphClockCmd(PWC_FCG0_PERIPH_DMA1 | PWC_FCG0_PERIPH_DMA2,Enable);
	PWC_Fcg0PeriphClockCmd(PWC_FCG0_PERIPH_AOS,Enable); //Automatic Operation System
	DMA_Cmd(dma, Enable);
	uart_SetupRxDMA(uart_fifo_rx, RX_FIFO_SZ);
	DMA_SetTriggerSrc(dma, dma_ch_rx, EVT_USART1_RI);
	uart_fifo_rn = 0;
#endif

	USART_FuncCmd(uart, UsartRx, Enable);
	USART_FuncCmd(uart, UsartTx, Enable);

#if ENABLE_RX_INT == 1
	uart_rx_isr = NULL;
	int ch = sys_resource_malloc("IRQ", "UART1_RX_INT");
	if(ch >= 0) {
		uart_rx_irqn = (IRQn_Type) ch;
		stc_irq_regi_conf_t stcIrqRegiConf;
		stcIrqRegiConf.enIRQn = uart_rx_irqn;
		stcIrqRegiConf.enIntSrc = USART_RI_NUM;
		stcIrqRegiConf.pfnCallback = &UsartRxIrqCallback;
		enIrqRegistration(&stcIrqRegiConf);
	}

	NVIC_SetPriority(uart_rx_irqn, DDL_IRQ_PRIORITY_DEFAULT);
	NVIC_ClearPendingIRQ(uart_rx_irqn);
	NVIC_EnableIRQ(uart_rx_irqn);
	USART_FuncCmd(uart, UsartRxInt, Enable);
#endif
	return 0;
}

static int uart_putchar(int data)
{
#ifdef ENABLE_TX_DMA
	uint16_t widx_next = uart_fifo_tw + 1;
	widx_next -= (widx_next >= TX_FIFO_SZ) ? TX_FIFO_SZ : 0;
	while(widx_next == uart_fifo_tr) {
		/*deadloop wait ... to avoid write overflow
		uart_fifo_tr will be updated by dma_isr*/
		uart_tx_dma_update();
	}

	uart_fifo_tx[uart_fifo_tw] = (uint8_t)(data);
	uart_fifo_tw = widx_next;
	uart_tx_dma_update();
#else
	//while(!USART_GetStatus(uart, UsartTxEmpty));
	//USART_SendData(uart, data);
	while(!(uart->SR & UsartTxEmpty));
	uart->DR_f.TDR = data;
#endif
	return 0;
}

static int uart_IsNotEmpty(void)
{
	int ret;
#ifdef ENABLE_RX_DMA
	int rn = RX_FIFO_SZ - DMA_GetDesRptSize(dma, dma_ch_rx);// - 1;
	ret = rn - uart_fifo_rn;
	ret += (ret < 0) ? RX_FIFO_SZ : 0;
#else
	//ret = USART_GetStatus(uart, UsartRxNoEmpty) ? 1 : 0;
	ret = uart->SR & UsartRxNoEmpty;
#endif
	return ret;
}

static int uart_getch(void)
{
	int ret;

	/*wait for a char*/
	while(1) {
		ret = uart_IsNotEmpty();
		if(ret) break;
	}

#ifdef ENABLE_RX_DMA
	ret = uart_fifo_rx[uart_fifo_rn];
	uart_fifo_rn ++;
	if(uart_fifo_rn >= RX_FIFO_SZ)
		uart_fifo_rn = 0;
#else
	//ret = USART_RecData(uart);
	ret = uart->DR_f.RDR;
#endif
	return ret;
}

static int uart_ioctl(int cmd, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, cmd);

	switch(cmd) {
#if ENABLE_RX_INT == 1
	case UART_IOCTL_ISR_RX:
		uart_isr_rx = va_arg(args, uart_isr_rx_t);
		break;
#endif
	case UART_IOCTL_PRIV_SET:
		uart_priv_data = va_arg(args, void *);
		break;
	case UART_IOCTL_PRIV_GET:
		{
			void **priv = va_arg(args, void **);
			*priv = uart_priv_data;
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

#ifdef ENABLE_TX_DMA
static void uart_SetupTxDMA(void *p, int n)
{
	stc_dma_config_t stcDmaInit;
	MEM_ZERO_STRUCT(stcDmaInit);
	DMA_ChannelCmd(dma, dma_ch_tx, Disable);

	stcDmaInit.u16TransferCnt = n;

	stcDmaInit.u16BlockSize = 1UL;
	stcDmaInit.u32SrcAddr = (uint32_t) p;
	stcDmaInit.u32DesAddr = (uint32_t)(&uart->DR);

	stcDmaInit.stcDmaChCfg.enSrcInc = AddressIncrease;
	stcDmaInit.stcDmaChCfg.enDesInc = AddressFix;
	stcDmaInit.stcDmaChCfg.enIntEn = Disable;
	stcDmaInit.stcDmaChCfg.enTrnWidth = Dma8Bit;
	DMA_InitChannel(dma, dma_ch_tx, &stcDmaInit);
	DMA_ChannelCmd(dma, dma_ch_tx, Enable);
}

static int uart_tx_dma_request(void)
{
	/*note:
	TI event will be given only when
	- UsartTx disable -> enable (may have h/w issues)
	- data move from TDR to tx shift register
	so: please manual send a char 1st to activate the dma!
	*/

	int retry_ms = 5;
	int n2tx;

	//tx over?
	if(uart_tx_dma_sending) {
		int ready = 1;
		if(uart_tx_dma_sending > 1) {
			//ready = DMA_GetIrqFlag(dma, dma_ch_tx, TrnCpltIrq);
			//if(ready) DMA_ClearIrqFlag(dma, dma_ch_tx, TrnCpltIrq);
			ready = 0;
			if(DMA_GetTransferCnt(dma, dma_ch_tx) == 0) {
				//mdelay(2);
				ready = 1;
			}
		}

		//note: must after dma check, because uart may busy on last dma transfer!!
		if(!(uart->SR & UsartTxEmpty)) {
			ready = 0;
		}

		//transfer ready, update ridx
		if(ready) {
			int ridx = uart_fifo_tr + uart_tx_dma_sending;
			ridx -= (ridx >= TX_FIFO_SZ) ? TX_FIFO_SZ : 0;
			uart_fifo_tr = ridx;

			uart_tx_dma_sending = 0;
		}
	}

	//send new
	sys_verify(uart_tx_dma_sending == 0);
	n2tx = uart_fifo_tw - uart_fifo_tr;
	n2tx += (n2tx < 0) ? TX_FIFO_SZ : 0;
	sys_verify(n2tx	> 0);
	uart_tx_dma_sending = 1;
	if(n2tx > 1) { //set-up dma
		int head = uart_fifo_tr + 1;
		int rail = uart_fifo_tw;
		head -= (head >= TX_FIFO_SZ) ? TX_FIFO_SZ : 0;
		rail = (rail >= head) ? rail : TX_FIFO_SZ;
		int n = rail - head;
		uart_SetupTxDMA(uart_fifo_tx + head, n);
		uart_tx_dma_sending += n;
	}

	uart->DR_f.TDR = uart_fifo_tx[uart_fifo_tr];

	if(uart_fifo_tw == uart_fifo_tr) {
		retry_ms = 0;
	}

error:
  return n2tx ? retry_ms : 0;
}

void uart_tx_dma_update(void)
{
	int retry_ms = uart_tx_dma_request();
	if(retry_ms) sys_alarm(retry_ms, uart_tx_dma_request);
}
#endif

#ifdef ENABLE_RX_DMA
static void uart_SetupRxDMA(void *p, int n)
{
	stc_dma_config_t stcDmaInit;
	MEM_ZERO_STRUCT(stcDmaInit);
	DMA_ChannelCmd(dma, dma_ch_rx, Disable);

	/*0 means transfer count = infinity
	do not set to n, transfer will stoped after n transfer*/
	stcDmaInit.u16TransferCnt = 0;

	stcDmaInit.u16BlockSize = 1u;
	stcDmaInit.u32SrcAddr = ((uint32_t)(&uart->DR) + 2ul);
	stcDmaInit.u32DesAddr = (uint32_t) p;
	stcDmaInit.u16DesRptSize = n; //circ buf

	stcDmaInit.stcDmaChCfg.enSrcInc = AddressFix;
	stcDmaInit.stcDmaChCfg.enDesInc = AddressIncrease;
	stcDmaInit.stcDmaChCfg.enIntEn = Disable;
	stcDmaInit.stcDmaChCfg.enTrnWidth = Dma8Bit;
	stcDmaInit.stcDmaChCfg.enDesRptEn = Enable;
	DMA_InitChannel(dma, dma_ch_rx, &stcDmaInit);
	DMA_ChannelCmd(dma, dma_ch_rx, Enable);
}
#endif

uart_bus_t uart1 = {
	.init = uart_Init,
	.send = uart_putchar,
	.recv = uart_getch,
	.poll = uart_IsNotEmpty,
	.ioctl = uart_ioctl,
};

#if ENABLE_RX_INT == 1
static void UsartRxIrqCallback(void)
{
	uint32_t data = uart->DR_f.RDR;
	if(uart_rx_isr) {
		USARTx->CR1_f.RIE = 0;
		uart_rx_isr(&uart1, data);
		USARTx->CR1_f.RIE = 1;
	}
}
#endif
