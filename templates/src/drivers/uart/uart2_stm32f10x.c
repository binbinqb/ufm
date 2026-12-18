/* console.c
 * 	miaofng@2009 initial version
 *	miaofng@2010 update to new api format
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "stm32f1xx.h"
#include "stm32f1xx_ll_usart.h"
#include "stm32f1xx_ll_dma.h"

#define uart USART2
#define DMAx DMA1
#define dma_ch_tx LL_DMA_CHANNEL_7
#define dma_ch_rx LL_DMA_CHANNEL_6

/*txdma mode has bugs!! in case of 115200bps
send 100bytes = 8.6mS
send 1000bytes = 86mS
you could also increase the uart speed to 921600bps
*/
#undef CONFIG_UART2_TXFIFO_SZ
#define CONFIG_UART2_TXFIFO_SZ 0

#if CONFIG_UART2_TXFIFO_SZ > 0
#define ENABLE_TX_DMA 1
#define TX_FIFO_SZ CONFIG_UART2_TXFIFO_SZ
static char uart_fifo_tx[TX_FIFO_SZ];
static short uart_fifo_tn; //nr of bytes to send
static short uart_fifo_tp; //pos of tx fifo start
static void uart_SetupTxDMA(void *p, int n);
#endif

#if CONFIG_UART2_RXFIFO_SZ > 0
#define ENABLE_RX_DMA 1
#define RX_FIFO_SZ CONFIG_UART2_RXFIFO_SZ
static char uart_fifo_rx[RX_FIFO_SZ];
static short uart_fifo_rn;
static void uart_SetupRxDMA(void *p, int n);
#endif

static int uart_Init(const uart_cfg_t *cfg)
{
	__HAL_RCC_USART2_CLK_ENABLE();
	LL_USART_InitTypeDef ll_uart;

	const char *mode = "8N1";
#if CONFIG_UART_PARITY == 1
	if((cfg->mode != NULL) && (cfg->mode[0] != '\0')) mode = cfg->mode;
#endif

	/*init serial port*/
	ll_uart.BaudRate     = cfg->baud;
	ll_uart.DataWidth    = LL_USART_DATAWIDTH_8B;
	ll_uart.StopBits     = LL_USART_STOPBITS_1;
	ll_uart.Parity       = LL_USART_PARITY_NONE;
	ll_uart.OverSampling = LL_USART_OVERSAMPLING_16;
	ll_uart.TransferDirection   = LL_USART_DIRECTION_TX_RX;
	ll_uart.HardwareFlowControl = LL_USART_HWCONTROL_NONE;

	ll_uart.DataWidth    = (mode[0] == '9') ? LL_USART_DATAWIDTH_9B : ll_uart.DataWidth;
	ll_uart.DataWidth    = (mode[1] != 'N') ? LL_USART_DATAWIDTH_9B : ll_uart.DataWidth;
	ll_uart.StopBits     = (mode[2] == '2') ? LL_USART_STOPBITS_2   : ll_uart.StopBits;
	ll_uart.Parity       = (mode[1] == 'E') ? LL_USART_PARITY_EVEN  : ll_uart.Parity;
	ll_uart.Parity       = (mode[1] == 'O') ? LL_USART_PARITY_ODD   : ll_uart.Parity;
	sys_assert(LL_USART_Init(uart, &ll_uart) == SUCCESS);

#ifdef ENABLE_TX_DMA
	__HAL_RCC_DMA1_CLK_ENABLE();
	uart_SetupTxDMA(uart_fifo_tx, 0);
	LL_USART_EnableDMAReq_TX(uart);
	uart_fifo_tn = 0;
	uart_fifo_tp = 0;
#endif

#ifdef ENABLE_RX_DMA
	__HAL_RCC_DMA1_CLK_ENABLE();
	uart_SetupRxDMA(uart_fifo_rx, RX_FIFO_SZ);
	LL_USART_EnableDMAReq_RX(uart);
	uart_fifo_rn = 0;
#endif

#if CONFIG_UART_WITH_LIN == 1
	if(cfg->lin) {
		USART_LINBreakDetectLengthConfig(uart, USART_LINBreakDetectLength_11b);
		USART_LINCmd(uart, ENABLE);
	}
#endif

	LL_USART_Enable(uart);
	return 0;
}

static int uart_putchar(int data)
{
	char c = (char) data;
#ifdef ENABLE_TX_DMA
	int i, j, n;

	//wait ... no enough fifo space to use
	do {
		n = DMA_GetCurrDataCounter(dma_ch_tx);
	} while(TX_FIFO_SZ - n < 1);

	//copy
	DMA_Cmd(dma_ch_tx, DISABLE);
	n = DMA_GetCurrDataCounter(dma_ch_tx);
	uart_fifo_tp += uart_fifo_tn - n;
	if(uart_fifo_tp + n + 2 >  TX_FIFO_SZ) {
		for(i = 0, j = uart_fifo_tp; i < n; i ++, j ++) {
			if(i != j)
				uart_fifo_tx[i] = uart_fifo_tx[j];
		}
		uart_fifo_tp = 0;
	}
	else {
		i = uart_fifo_tp + n;
	}

	uart_fifo_tx[i ++] = c;
	n ++;

	uart_fifo_tn = n;
	uart_SetupTxDMA(uart_fifo_tx + uart_fifo_tp, n);
#else
	uart->DR = data;
	while((uart->SR & LL_USART_SR_TXE) == 0);
	while((uart->SR & LL_USART_SR_TC ) == 0);
#endif
	return 0;
}

static int uart_IsNotEmpty(void)
{
	int ret;
#ifdef ENABLE_RX_DMA
	//while(USART_GetFlagStatus(uart, USART_FLAG_RXNE) == SET); //wait for Data Transfer to DMA
	int rn = RX_FIFO_SZ - LL_DMA_GetDataLength(DMAx, dma_ch_rx);
	ret = rn - uart_fifo_rn;
	ret += (ret < 0) ? RX_FIFO_SZ : 0;
#else
	ret = (uart->SR & LL_USART_SR_RXNE ) ? 1 : 0;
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
	ret = uart->DR;
#endif
	return ret;
}

#if CONFIG_UART_WITH_LIN == 1
static int uart_sync(int pid)
{
	int parity0 = (pid & (1 << 0)) ^ (pid & (1 << 1)) ^ (pid & (1 << 2)) ^ (pid & (1 << 4));
	int parity1 = (pid & (1 << 1)) ^ (pid & (1 << 3)) ^ (pid & (1 << 4)) ^ (pid & (1 << 5));

	//flush
	while(uart_IsNotEmpty()) uart_getch();

	USART_SendBreak(uart);
	uart_putchar(0x55); //sync word
	uart_putchar(pid | (parity0 << 6) | (parity1 << 7));

	//flush, remove 0x00(BREAK) + 0x55 + pid
	//in some cases, lin may not receive the data itself sent
	//so we add a poll() condition first
	if(uart_IsNotEmpty()) {
		uart_getch();
		uart_getch();
		uart_getch();
	}
	return 0;
}
#endif

#ifdef ENABLE_TX_DMA
static void uart_SetupTxDMA(void *p, int n)
{
	LL_DMA_InitTypeDef DMA_InitStructure;

	LL_DMA_DisableChannel(DMAx, dma_ch_tx);
	LL_DMA_DeInit(DMAx, dma_ch_tx);
	DMA_InitStructure.PeriphOrM2MSrcAddress = (int)(&uart->DR);
	DMA_InitStructure.MemoryOrM2MDstAddress = (uint32_t)p;
	DMA_InitStructure.Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH;
	DMA_InitStructure.NbData = n;
	DMA_InitStructure.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
	DMA_InitStructure.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
	DMA_InitStructure.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE;
	DMA_InitStructure.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE;
	DMA_InitStructure.Mode = LL_DMA_MODE_NORMAL;
	DMA_InitStructure.Priority = LL_DMA_PRIORITY_LOW;
	LL_DMA_Init(DMAx, dma_ch_tx, &DMA_InitStructure);
	LL_DMA_EnableChannel(DMAx, dma_ch_tx);
}
#endif

#ifdef ENABLE_RX_DMA
static void uart_SetupRxDMA(void *p, int n)
{
	LL_DMA_InitTypeDef DMA_InitStructure;

	LL_DMA_DisableChannel(DMAx, dma_ch_rx);
	LL_DMA_DeInit(DMAx, dma_ch_rx);
	DMA_InitStructure.PeriphOrM2MSrcAddress = (int)(&uart->DR);
	DMA_InitStructure.MemoryOrM2MDstAddress = (uint32_t)p;
	DMA_InitStructure.Direction = LL_DMA_DIRECTION_PERIPH_TO_MEMORY;
	DMA_InitStructure.NbData = n;
	DMA_InitStructure.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
	DMA_InitStructure.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
	DMA_InitStructure.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE;
	DMA_InitStructure.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE;
	DMA_InitStructure.Mode = LL_DMA_MODE_CIRCULAR;
	DMA_InitStructure.Priority = LL_DMA_PRIORITY_LOW;
	LL_DMA_Init(DMAx, dma_ch_rx, &DMA_InitStructure);
	LL_DMA_EnableChannel(DMAx, dma_ch_rx);
}
#endif

uart_bus_t uart2 = {
	.init = uart_Init,
	.send = uart_putchar,
	.recv = uart_getch,
	.poll = uart_IsNotEmpty,

#if CONFIG_UART_WITH_LIN == 1
	.sync = uart_sync,
#endif
};
