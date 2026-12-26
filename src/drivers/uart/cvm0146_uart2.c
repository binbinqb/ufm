/**
 * @file cvm0146_uart2.c
 * @brief UART2 receive ring and selectable polling or interrupt transmit.
 */
#include "ulp/sys.h"
#include "ulp/uart.h"

#if CONFIG_UART2_RXFIFO_SZ < 2
#error "UART2 needs at least two RX buffer slots"
#endif

#if CONFIG_UART2_TXFIFO_SZ < 0 || CONFIG_UART2_TXFIFO_SZ == 1
#error "UART2 TX needs zero or at least two slots"
#endif

/* 在调试器查看未接受的字节数，包括队满和轮询超时。 */
static volatile uint32_t tx_rejected;

#if CONFIG_UART2_TXFIFO_SZ > 0
/*
 * 前台写入 -> tx_head ... tx_tail -> 中断取出 -> 发送寄存器
 * 留一个空位区分满和空。队满拒绝新字节，不能覆盖已排队的数据。
 */
static uint8_t tx[CONFIG_UART2_TXFIFO_SZ];
static volatile unsigned tx_head;
static volatile unsigned tx_tail;

bool uart2_tx_pending(void)
{
	return tx_head != tx_tail;
}

/** @brief Hand at most one byte to the peripheral per interrupt. */
static void transmit_ready(UartDrvType *uart)
{
	if (tx_head == tx_tail) {
		return;
	}
	if (!UartDrv_GetStatus(uart, UARTDRV_STATUS_TDRE)) {
		return;
	}

	UartDrv_TxData(uart, tx[tx_tail]);
	tx_tail = (tx_tail + 1U) % sizeof(tx);
	if (tx_head == tx_tail) {
		UartDrv_SetInterruptReq(uart, UARTDRV_ISR_SRC_TX_EMPTY, false);
	}
}
#endif

static uint8_t rx[CONFIG_UART2_RXFIFO_SZ];
static volatile unsigned head, tail;

void UART2_RxTx_Handler(void)
{
	UartDrvType *uart = &cvm_mcu.uartDrv2;
#if CONFIG_UART2_TXFIFO_SZ > 0
	transmit_ready(uart);
#endif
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
	tx_rejected = 0;
#if CONFIG_UART2_TXFIFO_SZ > 0
	tx_head = 0;
	tx_tail = 0;
	UartDrv_SetInterruptReq(uart, UARTDRV_ISR_SRC_TX_EMPTY, false);
#endif
	UartDrv_SetTxWater(uart, 0);
	UartDrv_SetRxWater(uart, 0);
	UartDrv_SetInterruptReq(uart, UARTDRV_ISR_SRC_RX_FULL, true);
	NVIC_ClearPendingIRQ(UART2_RxTx_IRQn);
	NVIC_EnableIRQ(UART2_RxTx_IRQn);
	return 0;
}

/**
 * @brief Submit one foreground byte. Success does not mean wire completion.
 * @param[in] data Low eight bits to transmit.
 * @return Zero if accepted, -1 on queue full or polling timeout.
 */
static int send_byte(int data)
{
	UartDrvType *uart = &cvm_mcu.uartDrv2;
#if CONFIG_UART2_TXFIFO_SZ > 0
	unsigned next = (tx_head + 1U) % sizeof(tx);
	if (next == tx_tail) {
		++tx_rejected;
		return -1;
	}

	/* 只有前台写入。先放数据，再公布写位置，最后打开空寄存器中断。 */
	tx[tx_head] = (uint8_t)data;
	__DMB();
	uint32_t mask = __get_PRIMASK();
	__disable_irq();
	bool was_empty = tx_head == tx_tail;
	tx_head = next;
	if (was_empty) {
		UartDrv_SetInterruptReq(uart, UARTDRV_ISR_SRC_TX_EMPTY, true);
	}
	__set_PRIMASK(mask);
	return 0;
#else
	/* 限制读取次数，SysTick 暂停也能退出。 */
	for (unsigned i = 0; i < 100000U; ++i) {
		if (UartDrv_GetStatus(uart, UARTDRV_STATUS_TDRE)) {
			UartDrv_TxData(uart, (uint8_t)data);
			return 0;
		}
	}
	++tx_rejected;
	return -1;
#endif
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
