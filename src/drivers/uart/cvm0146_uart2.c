#include "ulp/sys.h"
#include "ulp/uart.h"

#if CONFIG_UART2_RXFIFO_SZ < 2
#error "UART2 needs at least two RX buffer slots"
#endif

static uint8_t rx[CONFIG_UART2_RXFIFO_SZ];
static volatile unsigned head, tail;

void UART2_RxTx_Handler(void)
{
	UartDrvType *uart = &cvm_mcu.uartDrv2;
	while (UartDrv_GetRxCounter(uart)) {
		uint8_t data = (uint8_t)UartDrv_RxData(uart);
		unsigned next = (head + 1) % sizeof(rx);
		if (next != tail) {
			rx[head] = data;
			__DMB();
			head = next;
		}
	}
	if (UartDrv_GetStatus(uart, UARTDRV_STATUS_ORE))
		UartDrv_ClearStatus(uart, UARTDRV_STATUS_ORE);
}

static int init(const uart_cfg_t *cfg)
{
	UartDrvType *uart = &cvm_mcu.uartDrv2;
	ClockDrv_ModuleClkConfigType clock = {
		.gating = true, .source = CLOCKDRV_FIRC, .div = 1
	};
	if (!cfg || !cfg->baud || cfg->lin || cfg->cts_rts)
		return -1;
	if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_FIRC_DIV2, &clock))
		return -1;
	clock.source = CLOCKDRV_FIRC_DIV2;
	if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, CLOCKDRV_UART2, &clock))
		return -1;

	UartDrv_InitCfgType config;
	UartDrv_GetDefaultConfig(&config);
	config.basicParameters.baudRate = cfg->baud;
	if (!ClockDrv_GetFreq(&cvm_mcu.clockDrv, CLOCKDRV_UART2, &config.basicParameters.busClockFreq))
		return -1;

	NVIC_DisableIRQ(UART2_RxTx_IRQn);
	head = tail = 0;
	UartDrv_SetConfig(uart, &config);
	UartDrv_SetTxWater(uart, 0);
	UartDrv_SetRxWater(uart, 0);
	UartDrv_SetInterruptReq(uart, UARTDRV_ISR_SRC_RX_FULL, true);
	NVIC_ClearPendingIRQ(UART2_RxTx_IRQn);
	NVIC_EnableIRQ(UART2_RxTx_IRQn);
	return 0;
}

static int send_byte(int data)
{
	while (!UartDrv_GetStatus(&cvm_mcu.uartDrv2, UARTDRV_STATUS_TDRE)) {}
	UartDrv_TxData(&cvm_mcu.uartDrv2, (uint8_t)data);
	return 0;
}

static int poll(void)
{
	return (head + sizeof(rx) - tail) % sizeof(rx);
}

static int recv_byte(void)
{
	if (head == tail)
		return -1;
	__DMB();
	int data = rx[tail];
	tail = (tail + 1) % sizeof(rx);
	return data;
}

uart_bus_t uart2 = {
	.init = init,
	.send = send_byte,
	.recv = recv_byte,
	.poll = poll,
};
