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
#define uart_ch UARTCH0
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
	stc_gpio_config_t stcGpioCfg;
	stc_uart_config_t stcConfig;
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
	Uart_EnableFunc(uart_ch, UartDmaRx);
	uart_fifo_rn = 0;
#endif

	stcMulti.enMulti_mode = UartNormal;
	Uart_SetMultiMode(uart_ch, &stcMulti);
	//Uart_SetMMDOrCk(uart_ch, UartEven);

	stcConfig.pstcIrqCb = NULL;
	stcConfig.bTouchNvic = FALSE;
	stcConfig.enRunMode = UartMode1;
	stcConfig.enStopBit = Uart1bit;
	Uart_Init(uart_ch, &stcConfig);

	Uart_SetClkDiv(uart_ch, Uart8Or16Div);
	stcBaud.u32Pclk = Sysctrl_GetPClkFreq();
	stcBaud.enRunMode = UartMode1;
	stcBaud.u32Baud = cfg->baud;
	uint16_t u16Scnt = Uart_CalScnt(uart_ch, &stcBaud);
	Uart_SetBaud(uart_ch, u16Scnt);

	Uart_ClrStatus(uart_ch, UartRC);
	Uart_EnableFunc(uart_ch, UartRx);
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
	stc_dma_config_t stcDmaConfig;
	DDL_ZERO_STRUCT(stcDmaConfig);

	Dma_Enable();
	stcDmaConfig.u32SrcAddress = (uint32_t) p;
	stcDmaConfig.u32DstAddress = (uint32_t) (&uart->SBUF);
	stcDmaConfig.bSrcAddrReloadCtl = TRUE;
	stcDmaConfig.bSrcBcTcReloadCtl = TRUE;
	stcDmaConfig.bDestAddrReloadCtl = FALSE;
	stcDmaConfig.bMsk = TRUE;
	stcDmaConfig.enDstAddrMode = AddressFix;
	stcDmaConfig.enSrcAddrMode = AddressIncrease;
	stcDmaConfig.u16BlockSize = 1;
	stcDmaConfig.u16TransferCnt = n;
	stcDmaConfig.enMode = DmaBlock;
	stcDmaConfig.enTransferWidth = Dma8Bit;
	stcDmaConfig.enRequestNum = Uart0TxTrig; //!!!
	Dma_InitChannel(dma_ch_tx, &stcDmaConfig);
	Dma_EnableChannel(dma_ch_tx);
	//dma->CONFB1_f.STAT = 0;
}
#endif

#ifdef ENABLE_RX_DMA
static void uart_SetupRxDMA(void *p, int n)
{
	stc_dma_config_t stcDmaConfig;
	DDL_ZERO_STRUCT(stcDmaConfig);

	Dma_Enable();
	stcDmaConfig.u32SrcAddress = (uint32_t) (&uart->SBUF);
	stcDmaConfig.u32DstAddress = (uint32_t) p;
	stcDmaConfig.bSrcAddrReloadCtl = FALSE;
	stcDmaConfig.bSrcBcTcReloadCtl = TRUE;
	stcDmaConfig.bDestAddrReloadCtl = TRUE;
	stcDmaConfig.bMsk = TRUE;
	stcDmaConfig.enDstAddrMode = AddressIncrease;
	stcDmaConfig.enSrcAddrMode = AddressFix;
	stcDmaConfig.u16BlockSize = 1;
	stcDmaConfig.u16TransferCnt = n;
	stcDmaConfig.enMode = DmaBlock;
	stcDmaConfig.enTransferWidth = Dma8Bit;
	stcDmaConfig.enRequestNum = Uart0RxTrig; //!!!
	Dma_InitChannel(dma_ch_rx, &stcDmaConfig);
	Dma_EnableChannel(dma_ch_rx);
	//dma->CONFB0_f.STAT = 0;
}
#endif

static void uart_on_halt_enter(void)
{
}

static void uart_on_halt_exit(const uart_cfg_t *cfg)
{
}

uart_bus_t uart0 = {
	.init = uart_Init,
	.putchar = uart_putchar,
	.getchar = uart_getch,
	.poll = uart_IsNotEmpty,
	.close = NULL, //uart_close,
	.on_halt_enter = uart_on_halt_enter, //uart_on_halt_enter,
	.on_halt_exit = uart_on_halt_exit, //uart_on_halt_exit,
};
