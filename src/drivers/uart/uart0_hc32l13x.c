/*
 * 	miaofng@2009 initial version
 *	miaofng@2010 update to new api format
 *  miaofng@2019 port to stm32l431
 *  miaofng@2020-01-12 port to hc32f030
 */

#include "ulp/sys.h"
#include "ulp/uart.h"
#include "uart.h"
#include "gpio.h"
#include "sysctrl.h"
#include "dmac.h"

#define uart M0P_UART0
#define uart_ch uart
#define dma M0P_DMAC
#define dma_ch_tx DmaCh1
#define dma_ch_rx DmaCh0

/*txdma mode has bugs!! in case of 115200bps
send 100bytes = 8.6mS
send 1000bytes = 86mS
you could also increase the uart speed to 921600bps
*/
#undef CONFIG_UART0_TF_SZ
#define CONFIG_UART0_TF_SZ 0

#if CONFIG_UART0_TF_SZ > 0
#define ENABLE_TX_DMA 1
#define TX_FIFO_SZ CONFIG_UART0_TF_SZ
static char uart_fifo_tx[TX_FIFO_SZ];
static short uart_fifo_tn; //nr of bytes to send
static short uart_fifo_tp; //pos of tx fifo start
static void uart_SetupTxDMA(void *p, int n);
#endif

#if CONFIG_UART0_RXFIFO_SZ > 0
#define ENABLE_RX_DMA 1
#define RX_FIFO_SZ CONFIG_UART0_RXFIFO_SZ
static char uart_fifo_rx[RX_FIFO_SZ];
static short uart_fifo_rn;
static void uart_SetupRxDMA(void *p, int n);
#endif

static int uart_Init(const uart_cfg_t *cfg)
{
	stc_gpio_cfg_t stcGpioCfg;
	stc_uart_cfg_t stcConfig;
	stc_uart_multimode_t stcMulti;
	stc_uart_baud_t stcBaud;

	DDL_ZERO_STRUCT(stcGpioCfg);
	DDL_ZERO_STRUCT(stcConfig);
	DDL_ZERO_STRUCT(stcMulti);
	DDL_ZERO_STRUCT(stcBaud);

	/* Peripheral clock enable */
	Sysctrl_SetPeripheralGate(SysctrlPeripheralGpio, TRUE);
	Sysctrl_SetPeripheralGate(SysctrlPeripheralUart0, TRUE); //!!!

	/**USART1 GPIO Configuration
	PA9   ------> USART0_TX
	PA10   ------> USART0_RX
	*/
	stcGpioCfg.enDir = GpioDirOut;
	Gpio_Init(GpioPortA, GpioPin9, &stcGpioCfg);
	Gpio_SetAfMode(GpioPortA, GpioPin9, GpioAf1);//TX
	stcGpioCfg.enDir = GpioDirIn;
	Gpio_Init(GpioPortA, GpioPin10, &stcGpioCfg);
	Gpio_SetAfMode(GpioPortA, GpioPin10, GpioAf1);//RX

	stcConfig.enRunMode = UartMskMode1;
	stcConfig.enStopBit = UartMsk1bit;
	stcConfig.enMmdorCk = UartMskEven;
	stcConfig.stcBaud.u32Baud = cfg->baud;
	stcConfig.stcBaud.enClkDiv = UartMsk8Or16Div;
	stcConfig.stcBaud.u32Pclk = Sysctrl_GetPClkFreq();
	Uart_Init(uart_ch, &stcConfig);

#ifdef ENABLE_TX_DMA
	Sysctrl_SetPeripheralGate(SysctrlPeripheralDma, TRUE);
	uart_SetupTxDMA(uart_fifo_tx, 0);
	Uart_EnableFunc(uart_ch, UartDmaTx);
	uart_fifo_tn = 0;
	uart_fifo_tp = 0;
#endif

#ifdef ENABLE_RX_DMA
	Sysctrl_SetPeripheralGate(SysctrlPeripheralDma, TRUE);
	uart_SetupRxDMA(uart_fifo_rx, RX_FIFO_SZ);
	Uart_EnableFunc(uart_ch, UartDmaRxFunc);
	uart_fifo_rn = 0;
#endif

	Uart_ClrStatus(uart_ch, UartRC);
	//Uart_EnableFunc(uart_ch, UartRenFunc);
	return 0;
}

static int uart_putchar(int data)
{
#if 1
	while(uart->ISR_f.TXE == 0);
	uart->SBUF = (uint8_t) data;
#else
	Uart_SendData(uart_ch, data);
#endif
	return 0;
}

static int uart_IsNotEmpty(void)
{
	int ret;
#ifdef ENABLE_RX_DMA
	int rn = RX_FIFO_SZ - dma->CONFA0_f.TC - 1;
	ret = rn - uart_fifo_rn;
	ret += (ret < 0) ? RX_FIFO_SZ : 0;
#else
	ret = uart->ISR_f.RC ? 1 : 0;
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
	ret = uart->SBUF;
	uart->ICR_f.RCCF = 0;
#endif
	return ret;
}

#ifdef ENABLE_TX_DMA
static void uart_SetupTxDMA(void *p, int n)
{
	stc_dma_cfg_t stcDmaCfg;
	DDL_ZERO_STRUCT(stcDmaCfg);

	Dma_Enable();
	stcDmaCfg.u32SrcAddress = (uint32_t) p;
	stcDmaCfg.u32DstAddress = (uint32_t) (&uart->SBUF);
	stcDmaCfg.enSrcAddrReloadCtl = DmaMskSrcAddrReloadEnable;
	stcDmaCfg.enSrcBcTcReloadCtl = DmaMskBcTcReloadEnable;
	stcDmaCfg.enDestAddrReloadCtl = DmaMskDstAddrReloadDisable;
	stcDmaCfg.enTransferMode = DmaMskContinuousTransfer; //???
	stcDmaCfg.enDstAddrMode = DmaMskDstAddrFix;
	stcDmaCfg.enSrcAddrMode = DmaMskSrcAddrInc;
	stcDmaCfg.u16BlockSize = 1;
	stcDmaCfg.u16TransferCnt = 2;
	stcDmaCfg.enMode = DmaMskBlock;
	stcDmaCfg.enTransferWidth = DmaMsk8Bit;
	stcDmaCfg.enRequestNum = DmaUart0TxTrig; //!!!
	stcDmaCfg.enPriority = DmaMskPriorityFix;
	Dma_InitChannel(dma_ch_tx, &stcDmaCfg);
	Dma_EnableChannel(dma_ch_tx);
	//dma->CONFB1_f.STAT = 0;
}
#endif

#ifdef ENABLE_RX_DMA
static void uart_SetupRxDMA(void *p, int n)
{
	stc_dma_cfg_t stcDmaCfg;
	DDL_ZERO_STRUCT(stcDmaCfg);

	Dma_Enable();
	stcDmaCfg.u32SrcAddress = (uint32_t) (&uart->SBUF);
	stcDmaCfg.u32DstAddress = (uint32_t) p;
	stcDmaCfg.enSrcAddrReloadCtl = DmaMskSrcAddrReloadDisable;
	stcDmaCfg.enSrcBcTcReloadCtl = DmaMskBcTcReloadEnable;
	stcDmaCfg.enDestAddrReloadCtl = DmaMskDstAddrReloadEnable;
	stcDmaCfg.enTransferMode = DmaMskContinuousTransfer;
	stcDmaCfg.enDstAddrMode = DmaMskDstAddrInc;
	stcDmaCfg.enSrcAddrMode = DmaMskSrcAddrFix;
	stcDmaCfg.u16BlockSize = 1;
	stcDmaCfg.u16TransferCnt = n;
	stcDmaCfg.enMode = DmaMskBlock;
	stcDmaCfg.enTransferWidth = DmaMsk8Bit;
	stcDmaCfg.enRequestNum = DmaUart0RxTrig; //!!!
	stcDmaCfg.enPriority = DmaMskPriorityFix;
	Dma_InitChannel(dma_ch_rx, &stcDmaCfg);
	Dma_EnableChannel(dma_ch_rx);
	//dma->CONFB0_f.STAT = 0;
}
#endif

uart_bus_t uart0 = {
	.init = uart_Init,
	.send = uart_putchar,
	.recv = uart_getch,
	.poll = uart_IsNotEmpty,
};
