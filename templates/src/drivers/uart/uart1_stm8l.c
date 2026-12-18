/**
 *  \file uart1_stm8l.c
 *  \brief
 *  2018-11-29 initial version by miaofng
 */
#include "ulp/sys.h"
#include "ulp/uart.h"
#include "shell/ansi.h"

#define uart USART1
#define dma_ch_tx DMA1_Channel1
#define dma_ch_rx DMA1_Channel2

#if CONFIG_UART1_RXFIFO_SZ > 0
#define RX_FIFO_SZ CONFIG_UART1_RXFIFO_SZ
static char uart_fifo_rx[RX_FIFO_SZ];
static char uart_fifo_rn;
static void uart_SetupRxDMA(void *fifo, uint8_t szfifo);
#else
	#define RX_FIFO_SZ 0
#endif

static int uart_close(void)
{
	USART_DeInit(uart);
}

static int uart_Init(const uart_cfg_t *cfg)
{
	/* pin map:
		TXD		PC3
		RXD		PC2
	*/
	GPIO_Init(GPIOC, GPIO_Pin_3, GPIO_Mode_Out_PP_High_Fast);
	GPIO_Init(GPIOC, GPIO_Pin_2, GPIO_Mode_In_PU_No_IT);

	CLK_PeripheralClockConfig(CLK_Peripheral_USART1, ENABLE);
	USART_Init(
		uart,
		cfg->baud,
		USART_WordLength_8b,
		USART_StopBits_1,
		USART_Parity_No,
		(USART_Mode_TypeDef)(USART_Mode_Tx | USART_Mode_Rx)
	);

#if RX_FIFO_SZ > 0
	CLK_PeripheralClockConfig(CLK_Peripheral_DMA1, ENABLE);
	uart_SetupRxDMA(uart_fifo_rx, RX_FIFO_SZ);
	USART_DMACmd(uart, USART_DMAReq_RX, ENABLE);
	uart_fifo_rn = 0;
#endif
	return 0;
}

static void uart_on_halt_enter(void)
{
	USART_Cmd(uart, DISABLE);
	CLK_PeripheralClockConfig(CLK_Peripheral_USART1, DISABLE);
#if RX_FIFO_SZ > 0
	CLK_PeripheralClockConfig(CLK_Peripheral_DMA1, DISABLE);
#endif
}

static void uart_on_halt_exit(const uart_cfg_t *cfg)
{
	CLK_PeripheralClockConfig(CLK_Peripheral_USART1, ENABLE);
	USART_Cmd(uart, ENABLE);
#if RX_FIFO_SZ > 0
	CLK_PeripheralClockConfig(CLK_Peripheral_DMA1, ENABLE);
#endif
}

static int uart_IsNotEmpty(void)
{
	int ret;

	//error detection
	#define MSK_PE (1 << 0) //parity error
	#define MSK_FE (1 << 1) //frame error
	#define MSK_NF (1 << 2) //noise flag
	#define MSK_OR (1 << 3) //overrun error

	char sr = uart->SR;
	if(sr & MSK_OR){
		uart->DR;
#if CONFIG_DRIVER_CONSOLE == 1
		sys_error("uart1: over-run error detected!\n");
#endif
	}

#if RX_FIFO_SZ > 0
	int rn = dma_ch_rx->CNBTR;//DMA_GetCurrDataCounter(dma_ch_rx);
	rn = RX_FIFO_SZ - rn;
	ret = rn - uart_fifo_rn;
	ret += (ret < 0) ? RX_FIFO_SZ : 0;
#else
	ret = (int) USART_GetFlagStatus(uart, USART_FLAG_RXNE);
#endif
	return ret;
}

static int uart_putchar(int data)
{
	char c = (char) data;
	USART_SendData8(uart, c);
	while(USART_GetFlagStatus(uart, USART_FLAG_TXE) == RESET);
	return data;
}

static int uart_getch(void)
{
	int ret = 0;
	while(1) {
		ret = uart_IsNotEmpty();
		if(ret) break;
	}

#if RX_FIFO_SZ > 0
	ret = uart_fifo_rx[uart_fifo_rn];
	uart_fifo_rn ++;
	if(uart_fifo_rn >= RX_FIFO_SZ)
		uart_fifo_rn = 0;
#else
	ret = USART_ReceiveData8(uart);
#endif
	return ret;
}

#if RX_FIFO_SZ > 0
static void uart_SetupRxDMA(void *fifo, uint8_t szfifo)
{
	DMA_DeInit(dma_ch_rx);
	DMA_Init(
		dma_ch_rx,
		(uint32_t)fifo,
		(uint16_t)(&uart->DR),
		szfifo,
		DMA_DIR_PeripheralToMemory,
		DMA_Mode_Circular,
		DMA_MemoryIncMode_Inc,
		DMA_Priority_Low,
		DMA_MemoryDataSize_Byte
	);
	DMA_Cmd(dma_ch_rx, ENABLE);
	DMA_GlobalCmd(ENABLE);
}
#endif

uart_bus_t uart1 = {
	.init = uart_Init,
	.send = uart_putchar,
	.recv = uart_getch,
	.poll = uart_IsNotEmpty,
#if 0
	.close = uart_close,
	.on_halt_enter = uart_on_halt_enter,
	.on_halt_exit = uart_on_halt_exit,
#endif
};
