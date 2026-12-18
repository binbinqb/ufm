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
#include "CH57x_uart.h"
#include <intrinsics.h>

typedef struct {
	//00-03
	volatile uint8_t MCR;
	volatile uint8_t IER;
	volatile uint8_t FCR;
	volatile uint8_t LCR;
	//04-07
	volatile uint8_t IIR; //uart0 only
	volatile uint8_t LSR;
	volatile uint8_t MSR;
	volatile uint8_t :8;
	//08-0B
	union {
		volatile uint8_t RBR;
		volatile uint8_t THR;
	};
	volatile uint8_t :8;
	volatile uint8_t RFC;
	volatile uint8_t TFC;
	//0C-0F
	volatile uint8_t DL;
	volatile uint8_t :8;
	volatile uint8_t DIV;
	volatile uint8_t ADR; //uart0 only
} ch57x_uart_t;

#define UARTx ((ch57x_uart_t *)(&R8_UART3_MCR))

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
#define TX_FIFO_SZ CONFIG_UART3_TXFIFO_SZ
#if TX_FIFO_SZ > 0
	#define ENABLE_TX_INT 1
	static uint8_t uart_fifo_tx[TX_FIFO_SZ];
	static volatile uint16_t uart_fifo_tw; //idx to write
	static volatile uint16_t uart_fifo_tr; //idx to read(by ISR)
#endif

//rx support poll or int
#define RX_FIFO_SZ CONFIG_UART3_RXFIFO_SZ
#if RX_FIFO_SZ > 0
	#define ENABLE_RX_INT 1
	#if RX_FIFO_SZ > 8 //HW FIFO SIZE = 8
		static uint8_t uart_fifo_rx[RX_FIFO_SZ];
		static volatile uint16_t uart_fifo_rw;
		static volatile uint16_t uart_fifo_rr;
	#endif
#endif

#if ENABLE_RX_INT == 1
static uart_isr_rx_t uart_isr_rx = NULL;
#endif

static int init(const uart_cfg_t *cfg)
{
	UART3_DefInit();
	UART3_BaudRateCfg( cfg->baud );

#if ENABLE_RX_INT == 1
#if RX_FIFO_SZ > 8
	uart_fifo_rw = 0;
	uart_fifo_rr = 0;
#endif
	UART3_ByteTrigCfg( UART_1BYTE_TRIG );
	UART3_INTCfg( ENABLE, RB_IER_RECV_RDY); // | RB_IER_LINE_STAT
	NVIC_EnableIRQ( UART3_IRQn );
#endif
	return 0;
}

static int send(int data)
{
	UARTx->THR = data;
	while(UARTx->TFC == UART_FIFO_SIZE);
	return 0;
}

static int poll(void)
{
	int bytes = 0;
#if RX_FIFO_SZ > 8
	if(uart_fifo_rw != uart_fifo_rr) {
		bytes = uart_fifo_rw - uart_fifo_rr;
		bytes += bytes < 0 ? RX_FIFO_SZ : 0;
	}
#else
	bytes = UARTx->RFC;
#endif

	return bytes;
}

static int recv(void)
{
	int ret;

	/*wait for a char*/
	while(1) {
		ret = poll();
		if(ret) break;
	}

#if RX_FIFO_SZ > 8
	__disable_interrupt();
	ret = uart_fifo_rx[uart_fifo_rr];
	uint16_t ridx_next = uart_fifo_rr + 1;
	ridx_next -= (ridx_next >= RX_FIFO_SZ) ? RX_FIFO_SZ : 0;
	uart_fifo_rr = ridx_next;
	__enable_interrupt();
#else
	ret = UARTx->RBR;
#endif
	return ret;
}

static int ioctl(int cmd, int arg)
{
	int ecode = -1;
	switch(cmd) {
#if ENABLE_RX_INT == 1
	case UART_IOCTL_ISR_RX:
		uart_isr_rx = (uart_isr_rx_t) arg;
		break;
#endif
	default:
		sys_verify(1 == 0);
	}

	ecode = 0;
error:
	return ecode;
}

uart_bus_t uart3 = {
	.init = init,
	.send = send,
	.recv = recv,
	.poll = poll,
	.ioctl = ioctl,
};

#if ENABLE_RX_INT == 1
void UART3_IRQHandler(void)
{
	uint8_t irq_flag = UARTx->IIR & RB_IIR_INT_MASK;
	if(irq_flag == UART_II_RECV_RDY) {
		uint8_t data = UARTx->RBR;
#if RX_FIFO_SZ > 8
		uint16_t widx_next = uart_fifo_rw + 1;
		widx_next -= (widx_next >= RX_FIFO_SZ) ? RX_FIFO_SZ : 0;
		if(widx_next == uart_fifo_rr) {
			//overflow ... data lost
		}
		else {
			uart_fifo_rx[uart_fifo_rw] = data;
			uart_fifo_rw = widx_next;
		}
#endif
		if(uart_isr_rx) {
			uart_isr_rx(&uart3, data);
		}
	}
}
#endif
