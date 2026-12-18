/*
 * 	miaofng@2009 initial version
 *	miaofng@2010 update to new api format
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "stm32g0xx.h"
#include "stm32g0xx_ll_usart.h"
#include "stm32g0xx_ll_dma.h"
#include <stdarg.h>

#define UARTx USART3
#define DMAx DMA1
#define dma_ch_rx uart_dma_ch_rx

/*
why we need tx fifo?
- send too slow? increase the uart speed to 921600 ...
- send in isr(such as in lin_recv_isr)? :( ... must use tx fifo!!!
            RX      TX
LIN         INT     INT(to avoid long send wait)
4800BPS     DMA/INT INT(to avoid long send wait)
115200      DMA     POLL(/FIFO, 1byte = 1mS)
921600      DMA     POLL(/FIFO, 1byte = 0.1mS)
*/
#define TX_FIFO_SZ CONFIG_UART3_TXFIFO_SZ
#if TX_FIFO_SZ > 0
	#define ENABLE_TX_FIFO 1
	#if TX_FIFO_SZ > 8 //STM32G071 HW FIFO_SZ=8
		#define ENABLE_TX_INT 1
		static uint16_t uart_fifo_tx[TX_FIFO_SZ];
		static volatile uint16_t uart_fifo_tw; //idx to write
		static volatile uint16_t uart_fifo_tr; //idx to read(by ISR)
	#endif
#endif

//rx support poll or dma or fifo
#define RX_FIFO_SZ CONFIG_UART3_RXFIFO_SZ
#if RX_FIFO_SZ > 0
	#define ENABLE_RX_FIFO 1
	#if RX_FIFO_SZ > 8 //STM32G071 HW FIFO_SZ=8
		#define ENABLE_RX_DMA 1
		static int32_t uart_dma_ch_rx;
		static uint8_t uart_fifo_rx[RX_FIFO_SZ];
		static volatile uint16_t uart_fifo_rn;
		static void uart_SetupRxDMA(void *p, int n);
	#endif
#else
	//rx without fifo & dma??? my god, u must want to use int method
	#if CONFIG_UART_WITH_LIN == 1
	#define ENABLE_RX_INT 1
	#endif
#endif

#if CONFIG_UART_WITH_LIN == 1
	//note: hw do not support rx_fifo only mode
	#undef ENABLE_TX_FIFO
	#undef ENABLE_RX_FIFO
#endif

static void *uart_priv_data;
#if ENABLE_RX_INT == 1
static uart_isr_rx_t uart_isr_rx;
#endif

#define FLAG_LBD  (1 << 8)
#define FLAG_TXE  (1 << 7) //tx fifo not full
#define FLAG_TC   (1 << 6)
#define FLAG_RXNE (1 << 5) //rx fifo not empty

static int ioctl(int cmd, ...);
static int init(const uart_cfg_t *cfg)
{
	__HAL_RCC_USART3_CLK_ENABLE();
	LL_USART_InitTypeDef ll_uart;

	const char *mode = "8N1";
#if CONFIG_UART_PARITY == 1
	if((cfg->mode != NULL) && (cfg->mode[0] != '\0')) mode = cfg->mode;
#endif

	/*init serial port*/
	ll_uart.PrescalerValue = LL_USART_PRESCALER_DIV1;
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
	LL_USART_DeInit(UARTx);
	sys_assert(LL_USART_Init(UARTx, &ll_uart) == SUCCESS);
	LL_USART_ConfigAsyncMode(UARTx);
	LL_USART_DisableOverrunDetect(UARTx);

#if ENABLE_TX_INT == 1
	uart_fifo_tw = 0;
	uart_fifo_tr = 0;
#endif

#ifdef ENABLE_RX_DMA
	int ch = sys_resource_malloc("DMA1", "UART3_RX");
	sys_assert(ch >= 0);
	dma_ch_rx = ch;
	__HAL_RCC_DMA1_CLK_ENABLE();
	uart_SetupRxDMA(uart_fifo_rx, RX_FIFO_SZ);
	LL_USART_EnableDMAReq_RX(UARTx);
	uart_fifo_rn = 0;
#endif

#if ENABLE_RX_INT == 1
	uart_rx_isr = NULL;
	LL_USART_EnableIT_RXNE_RXFNE(UARTx);
#endif

#if ((ENABLE_TX_FIFO == 1) && (ENABLE_RX_FIFO == 1))
	//LL_USART_SetTXFIFOThreshold(UARTx, LL_USART_FIFOTHRESHOLD_1_8);
	//LL_USART_SetRXFIFOThreshold(UARTx, LL_USART_FIFOTHRESHOLD_1_8);
	LL_USART_EnableFIFO(UARTx);

	/*note: without overrun detect, fifo do not work!!!*/
	LL_USART_EnableOverrunDetect(UARTx);
#endif

#if CONFIG_UART_WITH_LIN == 1
	if(cfg->lin) {
		LL_USART_SetLINBrkDetectionLen(UARTx, LL_USART_LINBREAK_DETECT_11B);
		LL_USART_EnableLIN(UARTx);
		LL_USART_ClearFlag_LBD(UARTx);
		LL_USART_EnableIT_LBD(UARTx);
	}
#endif

#if (ENABLE_TX_INT == 1) || (ENABLE_RX_INT == 1)
	ioctl(UART_IOCTL_IRQ_EN, 1);
#endif

	//LL_USART_EnableIT_ERROR(UARTx);

	LL_USART_Enable(UARTx);
	/* Polling uart initialisation */
	while((!(LL_USART_IsActiveFlag_TEACK(UARTx))) || (!(LL_USART_IsActiveFlag_REACK(UARTx)))) {
	}
	return 0;
}

static int send(int data)
{
#if ENABLE_TX_INT == 1
	int tw = uart_fifo_tw + 1;
	tw -= tw >= TX_FIFO_SZ ? TX_FIFO_SZ : 0;
	while(tw == uart_fifo_tr); //overflow? deadloop ... wait
	LL_USART_DisableIT_TXE_TXFNF(UARTx);
	uart_fifo_tx[uart_fifo_tw] = (uint16_t) data;
	uart_fifo_tw = tw;
	LL_USART_EnableIT_TXE_TXFNF(UARTx);
#else
	#if CONFIG_UART_WITH_LIN == 1
	if(data == LIN_CODE_BREAK) {
		LL_USART_RequestBreakSending(UARTx);
	} else
	#endif
	{
		UARTx->TDR = data;
		while((UARTx->ISR & USART_ISR_TXE_TXFNF) == 0);
		//while((UARTx->ISR & USART_ISR_TC ) == 0);
	}
#endif
	return 0;
}

static int poll(void)
{
	int ret;
#ifdef ENABLE_RX_DMA
	//while(USART_GetFlagStatus(UARTx, USART_FLAG_RXNE) == SET); //wait for Data Transfer to DMA
	int rn = RX_FIFO_SZ - LL_DMA_GetDataLength(DMAx, dma_ch_rx);
	ret = rn - uart_fifo_rn;
	ret += (ret < 0) ? RX_FIFO_SZ : 0;
#else
	ret = (UARTx->ISR & USART_ISR_RXNE_RXFNE ) ? 1 : 0;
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
	ret = UARTx->RDR;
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
			if(yes) {
				//note: stm32g do not support sub priority
				NVIC_EnableIRQ(USART3_4_LPUART1_IRQn);
				NVIC_SetPriority(USART3_4_LPUART1_IRQn, SYS_PRIORITY_DEF);
			}
			else NVIC_DisableIRQ(USART3_4_LPUART1_IRQn);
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
	va_end(args);
	return ecode;
}

#ifdef ENABLE_RX_DMA
static void uart_SetupRxDMA(void *p, int n)
{
	LL_DMA_InitTypeDef DMA_InitStructure;

	LL_DMA_DisableChannel(DMAx, dma_ch_rx);
	LL_DMA_DeInit(DMAx, dma_ch_rx);
	DMA_InitStructure.PeriphOrM2MSrcAddress = (int)(&UARTx->RDR);
	DMA_InitStructure.MemoryOrM2MDstAddress = (uint32_t)p;
	DMA_InitStructure.Direction = LL_DMA_DIRECTION_PERIPH_TO_MEMORY;
	DMA_InitStructure.NbData = n;
	DMA_InitStructure.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
	DMA_InitStructure.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
	DMA_InitStructure.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE;
	DMA_InitStructure.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE;
	DMA_InitStructure.Mode = LL_DMA_MODE_CIRCULAR;
	DMA_InitStructure.Priority = LL_DMA_PRIORITY_LOW;
	DMA_InitStructure.PeriphRequest = LL_DMAMUX_REQ_USART3_RX;
	LL_DMA_Init(DMAx, dma_ch_rx, &DMA_InitStructure);
	LL_DMA_EnableChannel(DMAx, dma_ch_rx);
}
#endif

uart_bus_t uart3 = {
	.init = init,
	.send = send,
	.recv = recv,
	.poll = poll,
	.ioctl = ioctl,
};

#if (ENABLE_RX_INT == 1) || (ENABLE_TX_INT == 1)
void USART3_4_LPUART1_IRQHandler(void)
{
	uint16_t sr = UARTx->ISR;
	uint16_t ie = UARTx->CR1;

#if ENABLE_TX_INT == 1
	if(ie & FLAG_TXE) {
		if(sr & FLAG_TXE) {
			if(uart_fifo_tr != uart_fifo_tw) {
				uint16_t data = uart_fifo_tx[uart_fifo_tr];
				#if CONFIG_UART_WITH_LIN == 1
				if(data == LIN_CODE_BREAK) {
					LL_USART_RequestBreakSending(UARTx);
				} else
				#endif
				{
					UARTx->TDR = data;
				}

				int tr = uart_fifo_tr + 1;
				tr -= (tr >= TX_FIFO_SZ) ? TX_FIFO_SZ : 0;
				uart_fifo_tr = tr;
			}
			else { //tx fifo empty? disable it
				LL_USART_DisableIT_TXE_TXFNF(UARTx);
			}
		}
	}
#endif

#if ENABLE_RX_INT == 1
	if(sr & FLAG_LBD) {
		LL_USART_ClearFlag_LBD(UARTx);
		if(uart_isr_rx) uart_isr_rx(&uart3, LIN_CODE_BREAK);
	}

	if(sr & FLAG_RXNE) {
		uint16_t data = UARTx->RDR;
		if(uart_isr_rx) uart_isr_rx(&uart3, data);
	}
#endif
}
#endif
