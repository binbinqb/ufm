/*
 * 	miaofng@2009 initial version
 *	miaofng@2010 update to new api format
 *  miaofng@2019 port to stm32l431
 *  miaofng@2020-01-12 port to hc32f030
 *  miaofng@2021-12-07 port to hc32f460
 *  miaofng@2022-05-15 port to ch579
 *  - support 5/6/7/8 data bits
 *  - support 1/2 stop bits
 *  - at most 5Mbps
 *  - FIFO = 8Bytes
 *  - support break detection
 *  - support 485@uart0
 *  miaofng@2022-10-04 port to cm32m101a
 *  miaofng@2023-10-19 port to n32g032x
 *  - uart1&2 share a irq, fuck!!!(uart1&lpuart1 share a irq in stm32gxx)
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "ulp/gpio.h"
#include <stdarg.h>

#define UARTx USART1
#define DMA_CHx DMA_CH(dma_ch_rx_idx)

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

//tx support poll or int
#define TX_FIFO_SZ CONFIG_UART1_TXFIFO_SZ
#if TX_FIFO_SZ > 0
	#define ENABLE_TX_INT 1
	static uint16_t uart_fifo_tx[TX_FIFO_SZ];
	static volatile uint16_t uart_fifo_tw; //idx to write
	static volatile uint16_t uart_fifo_tr; //idx to read(by ISR)
#endif

//rx support poll or int
#define RX_FIFO_SZ CONFIG_UART1_RXFIFO_SZ
#if RX_FIFO_SZ > 0
	#define ENABLE_RX_DMA 1
	static int8_t dma_ch_rx_idx;
	static uint8_t uart_fifo_rx[RX_FIFO_SZ];
	static volatile uint16_t uart_fifo_rn;
	static void uart_SetupRxDMA(void *p, int n);
#else
	#if CONFIG_UART_WITH_LIN == 1
	#define ENABLE_RX_INT 1
	#endif
#endif

static void *uart_priv_data;
#if ENABLE_RX_INT == 1
static uart_isr_rx_t uart_isr_rx;
#endif

#define FLAG_LBD  (1 << 8)
#define FLAG_TXE  (1 << 7)
#define FLAG_TC   (1 << 6)
#define FLAG_RXNE (1 << 5)

static int ioctl(int cmd, ...);
static int init(const uart_cfg_t *cfg)
{
	RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_USART1, ENABLE);

	USART_InitType USART_InitStructure;
	USART_InitStructure.BaudRate = cfg->baud;
	USART_InitStructure.WordLength = USART_WL_8B;
	USART_InitStructure.StopBits = USART_STPB_1;
	USART_InitStructure.Parity = USART_PE_NO;
	USART_InitStructure.HardwareFlowControl = USART_HFCTRL_NONE;
	USART_InitStructure.Mode = USART_MODE_TX | USART_MODE_RX;
	USART_Init(UARTx, &USART_InitStructure);

#if TX_FIFO_SZ > 0
	uart_fifo_tw = 0;
	uart_fifo_tr = 0;
#endif

#ifdef ENABLE_RX_DMA
	dma_ch_rx_idx = sys_resource_malloc("DMA", "UART1_RX");
	uart_SetupRxDMA(uart_fifo_rx, RX_FIFO_SZ);	
	DMA_RequestRemap(DMA_REMAP_USART1_RX, DMA, DMA_CHx, ENABLE);
	DMA_EnableChannel(DMA_CHx, ENABLE);
	USART_EnableDMA(UARTx, USART_DMAREQ_RX, ENABLE );
	uart_fifo_rn = 0;
#endif

#if ENABLE_RX_INT == 1
	USART_ClrIntPendingBit(UARTx, USART_INT_RXDNE);
	USART_ConfigInt(UARTx, USART_INT_RXDNE, ENABLE);
#endif

#if CONFIG_UART_WITH_LIN == 1
	if(cfg->lin) {
		USART_LINBreakDetectLengthConfig(UARTx, USART_LINBDL_11B);
		USART_EnableLIN(UARTx, ENABLE);
		USART_ClrIntPendingBit(UARTx, USART_INT_LINBD);
		USART_ConfigInt(UARTx, USART_INT_LINBD, ENABLE);
	}
#endif

#if (ENABLE_TX_INT == 1) || (ENABLE_RX_INT == 1)
	NVIC_InitType NVIC_InitStructure;// = {0};
	NVIC_InitStructure.NVIC_IRQChannel = USART1_2_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
#endif

	USART_Enable(UARTx, ENABLE);
	return 0;
}

static int send(int data)
{
#if TX_FIFO_SZ > 0
	int tw = uart_fifo_tw + 1;
	tw -= tw >= TX_FIFO_SZ ? TX_FIFO_SZ : 0;
	while(tw == uart_fifo_tr); //overflow? deadloop ... wait
	ioctl(UART_IOCTL_IRQ_EN, 0);
	uart_fifo_tx[uart_fifo_tw] = (uint16_t) data;
	uart_fifo_tw = tw;
	USART_ConfigInt(UARTx, USART_INT_TXDE, ENABLE);
	ioctl(UART_IOCTL_IRQ_EN, 1);
#else
	#if CONFIG_UART_WITH_LIN == 1
	if(data == LIN_CODE_BREAK) {
		USART_SendBreak(UARTx);
	} else
	#endif
	{
		UARTx->DAT = data & 0x01FF;
		while((UARTx->STS & FLAG_TXE) == 0);
	}
#endif
	return 0;
}

static int poll(void)
{
	int ret;
#ifdef ENABLE_RX_DMA
	int rn = RX_FIFO_SZ - DMA_GetCurrDataCounter(DMA_CHx);
	ret = rn - uart_fifo_rn;
	ret += (ret < 0) ? RX_FIFO_SZ : 0;
#else
	ret = (UARTx->STS & FLAG_RXNE) ? 1 : 0;
#endif
	return ret;
}

static int recv(void)
{
	int ret;

	/*wait for a char*/
	while(1) {
		ret = poll();
		if(ret) break;
	}

#ifdef ENABLE_RX_DMA
	ret = uart_fifo_rx[uart_fifo_rn];
	uart_fifo_rn ++;
	if(uart_fifo_rn >= RX_FIFO_SZ)
		uart_fifo_rn = 0;
#else
	ret = UARTx->DAT;
#endif
	return ret;
}

static int ioctl(int cmd, ...)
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
#if (ENABLE_TX_INT == 1)||(ENABLE_RX_INT == 1)
	case UART_IOCTL_IRQ_EN:
		{
			int yes = va_arg(args, int);
			if(yes) NVIC_EnableIRQ(USART1_2_IRQn);
			else NVIC_DisableIRQ(USART1_2_IRQn);
		}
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
	return ecode;
}

#ifdef ENABLE_RX_DMA
static void uart_SetupRxDMA(void *p, int n)
{
	DMA_InitType DMA_InitStructure = {0};

	DMA_DeInit(DMA_CHx);
	DMA_InitStructure.PeriphAddr = (uint32_t)(&UARTx->DAT);
	DMA_InitStructure.MemAddr = (uint32_t)p;
	DMA_InitStructure.Direction = DMA_DIR_PERIPH_SRC;
	DMA_InitStructure.BufSize = n;
	DMA_InitStructure.PeriphInc = DMA_PERIPH_INC_DISABLE;
	DMA_InitStructure.DMA_MemoryInc = DMA_MEM_INC_ENABLE;
	DMA_InitStructure.PeriphDataSize = DMA_PERIPH_DATA_SIZE_BYTE;
	DMA_InitStructure.MemDataSize = DMA_MemoryDataSize_Byte;
	DMA_InitStructure.CircularMode = DMA_MODE_CIRCULAR;
	DMA_InitStructure.Priority = DMA_PRIORITY_MEDIUM;
	DMA_InitStructure.Mem2Mem = DMA_M2M_DISABLE;
	DMA_Init(DMA_CHx, &DMA_InitStructure);
}
#endif

uart_bus_t uart1 = {
	.init = init,
	.send = send,
	.recv = recv,
	.poll = poll,
	.ioctl = ioctl,
};

#if (ENABLE_RX_INT == 1) || (ENABLE_TX_INT == 1)
void USART1_2_IRQHandler(void)
{
	uint16_t sr = UARTx->STS;
#if ENABLE_TX_INT == 1
	if(sr & FLAG_TXE) {
		if(uart_fifo_tr != uart_fifo_tw) {
			uint16_t data = uart_fifo_tx[uart_fifo_tr];
			#if CONFIG_UART_WITH_LIN == 1
			if(data == LIN_CODE_BREAK) {
				USART_SendBreak(UARTx);
			} else
			#endif
			{
				UARTx->DAT = data;
			}

			int tr = uart_fifo_tr + 1;
			tr -= (tr >= TX_FIFO_SZ) ? TX_FIFO_SZ : 0;
			uart_fifo_tr = tr;
		}
		else { //tx fifo empty? disable it
			USART_ConfigInt(UARTx, USART_INT_TXDE, DISABLE);
		}
	}
#endif

#if ENABLE_RX_INT == 1
	if(sr & FLAG_LBD) {
		USART_ClrIntPendingBit(UARTx, USART_INT_LINBD);
		if(uart_isr_rx) uart_isr_rx(&uart1, LIN_CODE_BREAK);
	}

	if(sr & FLAG_RXNE) {
		USART_ClrIntPendingBit(UARTx, USART_INT_RXDNE);
		uint16_t data = UARTx->DATAR;
		if(uart_isr_rx) uart_isr_rx(&uart1, data);
	}
#endif
}
#endif
