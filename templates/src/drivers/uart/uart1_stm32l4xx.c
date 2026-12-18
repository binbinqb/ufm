/*
 * 	miaofng@2009 initial version
 *	miaofng@2010 update to new api format
 *  miaofng@2019 port to stm32l431
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "stm32l4xx_ll_gpio.h"
#include "stm32l4xx_ll_usart.h"
#include "stm32l4xx_ll_dma.h"
#include "stm32l4xx_ll_rcc.h"
#include "stm32l4xx_ll_bus.h"

#define uart USART1
#define dma DMA1
#define dma_ch_tx LL_DMA_CHANNEL_4
#define dma_ch_rx LL_DMA_CHANNEL_5

/*txdma mode has bugs!! in case of 115200bps
send 100bytes = 8.6mS
send 1000bytes = 86mS
you could also increase the uart speed to 921600bps
*/
#undef CONFIG_UART1_TF_SZ
#define CONFIG_UART1_TF_SZ 0

#if CONFIG_UART1_TF_SZ > 0
#define ENABLE_TX_DMA 1
#define TX_FIFO_SZ CONFIG_UART1_TF_SZ
static char uart_fifo_tx[TX_FIFO_SZ];
static short uart_fifo_tn; //nr of bytes to send
static short uart_fifo_tp; //pos of tx fifo start
static void uart_SetupTxDMA(void *p, int n);
#endif

#if CONFIG_UART1_RXFIFO_SZ > 0
#define ENABLE_RX_DMA 1
#define RX_FIFO_SZ CONFIG_UART1_RXFIFO_SZ
static char uart_fifo_rx[RX_FIFO_SZ];
static short uart_fifo_rn;
static void uart_SetupRxDMA(void *p, int n);
#endif

static int uart_Init(const uart_cfg_t *cfg)
{
	LL_USART_InitTypeDef USART_InitStruct = {0};
	LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_USART1);

#ifdef ENABLE_TX_DMA
	RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);
	uart_SetupTxDMA(uart_fifo_tx, 0);
	USART_DMACmd(uart, USART_DMAReq_Tx, ENABLE);
	uart_fifo_tn = 0;
	uart_fifo_tp = 0;
#endif

#ifdef ENABLE_RX_DMA
	LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_DMA1);
	uart_SetupRxDMA(uart_fifo_rx, RX_FIFO_SZ);
	LL_USART_EnableDMAReq_RX(uart);
	uart_fifo_rn = 0;
#endif

	USART_InitStruct.BaudRate = cfg->baud;
	USART_InitStruct.DataWidth = LL_USART_DATAWIDTH_8B;
	USART_InitStruct.StopBits = LL_USART_STOPBITS_1;
	USART_InitStruct.Parity = LL_USART_PARITY_NONE;
	USART_InitStruct.TransferDirection = LL_USART_DIRECTION_TX_RX;
	USART_InitStruct.HardwareFlowControl = LL_USART_HWCONTROL_NONE;
	USART_InitStruct.OverSampling = LL_USART_OVERSAMPLING_16;
#if CONFIG_UART1_CTS_RTS == 1
	USART_InitStruct.HardwareFlowControl = LL_USART_HWCONTROL_RTS_CTS;
#endif
	LL_USART_Init(uart, &USART_InitStruct);
	LL_USART_ConfigAsyncMode(uart);
	LL_USART_DisableOverrunDetect(uart); //do not overrun
	LL_USART_Enable(uart);
	return 0;
}

static int uart_putchar(int data)
{
	uart->TDR = (uint16_t)data;
	//while(LL_USART_IsActiveFlag_TXE(uart) == 0);
	while(LL_USART_IsActiveFlag_TC(uart) == 0);
	return 0;
}

static int uart_IsNotEmpty(void)
{
	int ret;
#ifdef ENABLE_RX_DMA
	int rn = RX_FIFO_SZ - LL_DMA_GetDataLength(dma, dma_ch_rx);
	ret = rn - uart_fifo_rn;
	ret += (ret < 0) ? RX_FIFO_SZ : 0;
#else
	ret = LL_USART_IsActiveFlag_RXNE(uart);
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
	ret = uart->RDR;
#endif
	return ret;
}

#ifdef ENABLE_TX_DMA
static void uart_SetupTxDMA(void *p, int n)
{
}
#endif

#ifdef ENABLE_RX_DMA
static void uart_SetupRxDMA(void *p, int n)
{
	LL_DMA_DeInit(dma, dma_ch_rx);
	/* USART1 DMA Init */
	LL_DMA_SetPeriphRequest(dma, dma_ch_rx, LL_DMA_REQUEST_2);
	LL_DMA_SetDataTransferDirection(dma, dma_ch_rx, LL_DMA_DIRECTION_PERIPH_TO_MEMORY);
	LL_DMA_SetChannelPriorityLevel(dma, dma_ch_rx, LL_DMA_PRIORITY_LOW);
	LL_DMA_SetMode(dma, dma_ch_rx, LL_DMA_MODE_CIRCULAR);
	LL_DMA_SetPeriphIncMode(dma, dma_ch_rx, LL_DMA_PERIPH_NOINCREMENT);
	LL_DMA_SetMemoryIncMode(dma, dma_ch_rx, LL_DMA_MEMORY_INCREMENT);
	LL_DMA_SetPeriphSize(dma, dma_ch_rx, LL_DMA_PDATAALIGN_BYTE);
	LL_DMA_SetMemorySize(dma, dma_ch_rx, LL_DMA_MDATAALIGN_BYTE);

	LL_DMA_SetMemoryAddress(dma, dma_ch_rx, (uint32_t) p);
	LL_DMA_SetPeriphAddress(dma, dma_ch_rx, (uint32_t)(&uart->RDR));
	LL_DMA_SetDataLength(dma, dma_ch_rx, n);
	LL_DMA_EnableChannel(dma, dma_ch_rx);
}
#endif

/*
static void uart_on_halt_enter(void)
{
	LL_USART_Disable(uart);
	LL_APB2_GRP1_DisableClock(LL_APB2_GRP1_PERIPH_USART1);
#if ENABLE_RX_DMA
	LL_AHB1_GRP1_DisableClock(LL_AHB1_GRP1_PERIPH_DMA1);
#endif
}

static void uart_on_halt_exit(const uart_cfg_t *cfg)
{
#ifdef ENABLE_RX_DMA
	LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_DMA1);
#endif
	LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_USART1);
	LL_USART_Enable(uart);
}
*/

uart_bus_t uart1 = {
	.init = uart_Init,
	.send = uart_putchar,
	.recv = uart_getch,
	.poll = uart_IsNotEmpty,
//	.on_halt_enter = uart_on_halt_enter, //uart_on_halt_enter,
//	.on_halt_exit = uart_on_halt_exit, //uart_on_halt_exit,
};
