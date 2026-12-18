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
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "ulp/gpio.h"
#include "ch32f20x.h"
#include "ch32f20x_usart.h"
#include "ch32f20x_rcc.h"
#include "ch32f20x_dma.h"
#include "ch32f20x_misc.h"
#include <stdarg.h>
#include <string.h>

#define UARTx USART2
#define DMAx DMA1
#define dma_ch_tx DMA1_Channel7
#define dma_ch_rx DMA1_Channel6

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
#define TX_FIFO_SZ CONFIG_UART2_TXFIFO_SZ
#if TX_FIFO_SZ > 0
	static uint16_t uart_fifo_tx[TX_FIFO_SZ];
	static volatile uint16_t uart_fifo_tw; //idx to write
	static volatile uint16_t uart_fifo_tr; //idx to read(by ISR)
#endif

//rx support poll or int
#define RX_FIFO_SZ CONFIG_UART2_RXFIFO_SZ
#if RX_FIFO_SZ > 0
	#define WITH_RX_DMA 1
	static uint8_t uart_fifo_rx[RX_FIFO_SZ];
	static volatile uint16_t uart_fifo_rn;
	static void uart_SetupRxDMA(void *p, int n);
#endif

static void *uart_priv_data;
static uart_isr_rx_t uart_isr_rx;
static struct {
	uint8_t tx_irq : 1;
	uint8_t tx_dma : 1;
	uint8_t rx_irq : 1;
	uint8_t rx_dma : 1;
	uint8_t lin    : 1;
} uart_flags;

#define FLAG_LBD  (1 << 8)
#define FLAG_TXE  (1 << 7)
#define FLAG_TC   (1 << 6)
#define FLAG_RXNE (1 << 5)

static int ioctl(int cmd, ...);
static int init(const uart_cfg_t *cfg)
{
	memset(&uart_flags, 0x00, sizeof(uart_flags));
	uart_flags.lin = uart_flags.lin;

#if TX_FIFO_SZ > 0
	uart_flags.tx_irq = 1;
	uart_fifo_tw = 0;
	uart_fifo_tr = 0;
#endif

#if RX_FIFO_SZ > 0
	uart_flags.rx_dma = 1;
	uart_fifo_rn = 0;
#endif

	if(uart_flags.lin) {
		uart_flags.tx_irq = 1;
		uart_flags.rx_irq = 1;
		uart_flags.tx_dma = 0;
		uart_flags.tx_dma = 0;
	}

	RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
	USART_InitTypeDef USART_InitStructure;
	USART_InitStructure.USART_BaudRate = cfg->baud;
	USART_InitStructure.USART_WordLength = USART_WordLength_8b;
	USART_InitStructure.USART_StopBits = USART_StopBits_1;
	USART_InitStructure.USART_Parity = USART_Parity_No;
	USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
	USART_InitStructure.USART_Mode = USART_Mode_Tx | USART_Mode_Rx;
	USART_DeInit(UARTx);
	USART_Init(UARTx, &USART_InitStructure);

#if WITH_RX_DMA == 1
	RCC_AHBPeriphClockCmd( RCC_AHBPeriph_DMA1, ENABLE );
	uart_SetupRxDMA(uart_fifo_rx, RX_FIFO_SZ);
	if(uart_flags.rx_dma) USART_DMACmd(UARTx, USART_DMAReq_Rx, ENABLE);
#endif

	if(uart_flags.lin) {
		USART_LINBreakDetectLengthConfig(UARTx, USART_LINBreakDetectLength_11b);
		USART_LINCmd(UARTx, ENABLE);
		ioctl(UART_IOCTL_IRQ_EN, 1);
	}

	USART_Cmd(UARTx, ENABLE);

	//always enable irq
	NVIC_InitTypeDef NVIC_InitStructure = {0};
	NVIC_InitStructure.NVIC_IRQChannel = USART2_IRQn;
	NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelSubPriority = SYS_PRIORITY_DEF;
	NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
	NVIC_Init(&NVIC_InitStructure);
	return 0;
}

static int send(int data)
{
#if TX_FIFO_SZ > 0
	if(uart_flags.tx_irq) {
		int tw = uart_fifo_tw + 1;
		tw -= tw >= TX_FIFO_SZ ? TX_FIFO_SZ : 0;
		while(tw == uart_fifo_tr); //overflow? deadloop ... wait

		USART_ITConfig(UARTx, USART_IT_TXE, DISABLE);
		uart_fifo_tx[uart_fifo_tw] = (uint16_t) data;
		uart_fifo_tw = tw;
		USART_ITConfig(UARTx, USART_IT_TXE, ENABLE);
	} else
#endif
	{
		if(uart_flags.lin && (data == LIN_CODE_BREAK)) {
			USART_SendBreak(UARTx);
		}
		else {
			UARTx->DATAR = data & 0x01FF;
			while((UARTx->STATR & FLAG_TXE) == 0);
		}
	}
	return 0;
}

static int poll(void)
{
	int ret;
#if WITH_RX_DMA == 1
	if(uart_flags.rx_dma) {
		int rn = RX_FIFO_SZ - DMA_GetCurrDataCounter(dma_ch_rx);
		ret = rn - uart_fifo_rn;
		ret += (ret < 0) ? RX_FIFO_SZ : 0;
	} else
#endif
	ret = (UARTx->STATR & FLAG_RXNE) ? 1 : 0;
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

#if WITH_RX_DMA == 1
	if(uart_flags.rx_dma) {
		ret = uart_fifo_rx[uart_fifo_rn];
		uart_fifo_rn ++;
		if(uart_fifo_rn >= RX_FIFO_SZ)
			uart_fifo_rn = 0;
	} else
#endif
	ret = UARTx->DATAR;
	return ret;
}

static int ioctl(int cmd, ...)
{
	int ecode = -1;
	va_list args;
	va_start(args, cmd);

	switch(cmd) {
	case UART_IOCTL_ISR_RX:
		uart_isr_rx = va_arg(args, uart_isr_rx_t);
		break;
	case UART_IOCTL_IRQ_EN: {
			uart_flags.rx_irq = va_arg(args, int);
			if(uart_flags.rx_irq) {
				if(uart_flags.rx_dma) {
					uart_flags.rx_dma = 0;
					USART_DMACmd(UARTx, USART_DMAReq_Rx, DISABLE);
				}
			}

			USART_ClearITPendingBit(UARTx, USART_IT_RXNE);
			USART_ITConfig(UARTx, USART_IT_RXNE, uart_flags.rx_irq ? ENABLE : DISABLE);
			if(uart_flags.lin) {
				USART_ClearITPendingBit(UARTx, USART_IT_LBD);
				USART_ITConfig(UARTx, USART_IT_LBD , uart_flags.rx_irq ? ENABLE : DISABLE);
			}
		}
		break;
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

#if WITH_RX_DMA == 1
static void uart_SetupRxDMA(void *p, int n)
{
	DMA_InitTypeDef DMA_InitStructure = {0};

	DMA_DeInit(dma_ch_rx);
	DMA_InitStructure.DMA_PeripheralBaseAddr = (uint32_t)(&UARTx->DATAR);
	DMA_InitStructure.DMA_MemoryBaseAddr = (uint32_t)p;
	DMA_InitStructure.DMA_DIR = DMA_DIR_PeripheralSRC;
	DMA_InitStructure.DMA_BufferSize = n;
	DMA_InitStructure.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
	DMA_InitStructure.DMA_MemoryInc = DMA_MemoryInc_Enable;
	DMA_InitStructure.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
	DMA_InitStructure.DMA_MemoryDataSize = DMA_MemoryDataSize_Byte;
	DMA_InitStructure.DMA_Mode = DMA_Mode_Circular;
	DMA_InitStructure.DMA_Priority = DMA_Priority_High;
	DMA_InitStructure.DMA_M2M = DMA_M2M_Disable;
	DMA_Init(dma_ch_rx, &DMA_InitStructure);
	DMA_Cmd(dma_ch_rx, ENABLE);
}
#endif

uart_bus_t uart2 = {
	.init = init,
	.send = send,
	.recv = recv,
	.poll = poll,
	.ioctl = ioctl,
};

void USART2_IRQHandler(void)
{
	uint16_t sr = UARTx->STATR;
	uint16_t ie = UARTx->CTLR1;

	if(ie & FLAG_TXE) {
		if(sr & FLAG_TXE) {
#if TX_FIFO_SZ > 0
			if(uart_fifo_tr != uart_fifo_tw) {
				uint16_t data = uart_fifo_tx[uart_fifo_tr];
				#if CONFIG_UART_WITH_LIN == 1
				if(data == LIN_CODE_BREAK) {
					USART_SendBreak(UARTx);
				} else
				#endif
				{
					UARTx->DATAR = data;
				}

				int tr = uart_fifo_tr + 1;
				tr -= (tr >= TX_FIFO_SZ) ? TX_FIFO_SZ : 0;
				uart_fifo_tr = tr;
			} else
#endif

			{ //tx fifo empty? disable it
				USART_ITConfig(UARTx, USART_IT_TXE, DISABLE);
			}
		}
	}

	if(ie & FLAG_LBD) {
		if(sr & FLAG_LBD) {
			USART_ClearITPendingBit(UARTx, USART_IT_LBD);
			if(uart_isr_rx) uart_isr_rx(&uart2, LIN_CODE_BREAK);
		}
	}

	if(ie & FLAG_RXNE) {
		if(sr & FLAG_RXNE) {
			USART_ClearITPendingBit(UARTx, USART_IT_RXNE);
			uint16_t data = UARTx->DATAR;
			if(uart_isr_rx) uart_isr_rx(&uart2, data);
		}
	}
}
