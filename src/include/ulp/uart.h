/*
 * Author    : dusk
 * miaofng@2010, api update to new format
 */

#ifndef __UART_H_
#define __UART_H_

#include "ulp/sys.h"
#include <stdint.h>
#include <stdbool.h>

//baudrate
enum {
	BAUD_300 = 300,
	BAUD_1200 = 1200,
	BAUD_2400 = 2400,
	BAUD_4800 = 4800,
	BAUD_9600 = 9600,
	BAUD_115200 = 115200,
	BAUD_230400 = 230400,
	BAUD_460800 = 460800,
	BAUD_921600 = 921600,
};

//wake ops, special support for keyword fast init protocol
enum {
	WAKE_EN, //enable goio drive mode
	WAKE_LO,
	WAKE_HI,
	WAKE_RS, //reset to normal uart mode
};

typedef const struct uart_bus_s uart_bus_t;
typedef struct uart_cfg_s uart_cfg_t;

struct uart_cfg_s {
	uint32_t baud;
	uint32_t lin : 1;
	uint32_t cts_rts : 1; //set 1 to enable

#if CONFIG_UART_PARITY == 1
	const char *mode;
#endif
};

#define UART_CFG_DEF { \
	.baud = BAUD_115200, \
}

typedef void (*uart_isr_rx_t)(const uart_bus_t *uart, uint16_t data);

enum {
	UART_IOCTL_ISR_RX,    //to set uart_isr_rx()
	UART_IOCTL_IRQ_EN,

	UART_IOCTL_PRIV_SET,  //int ioctl(PRIV_SET, void *)
	UART_IOCTL_PRIV_GET,  //int ioctl(PRIV_GET, void *)
};

struct uart_bus_s {
	int (*init)(const uart_cfg_t *cfg);
	int (*send)(int data);
	int (*recv)(void);
	int (*poll)(void); //return how many chars left in the rx buffer
	int (*ioctl)(int cmd, ...);
};

extern uart_bus_t *uart_cmd;
extern uart_bus_t uartg;
extern uart_bus_t uart0;
extern uart_bus_t uart1;
extern uart_bus_t uart2;
#if CONFIG_UART2_TXFIFO_SZ > 0
/** @return True while UART2 software queue still holds unsent bytes. */
bool uart2_tx_pending(void);
#endif
extern uart_bus_t uart3;
extern uart_bus_t uart4;
extern uart_bus_t uart5;
extern uart_bus_t uart6;
extern uart_bus_t uart7;
extern uart_bus_t uart8;

//api@uart_cmd
#if CONFIG_UART_CMD == 1
extern uart_bus_t *uart_cmd; //could be over-write by application
#endif

/*mode := NULL or "" or "8N1" or "8E1.5" or ..*/
static inline int uart_init(uart_bus_t *uart, int baud, const char *mode)
{
	uart_cfg_t cfg = {.lin = 0};
	cfg.baud = baud;
#if CONFIG_UART_PARITY == 1
	cfg.mode = mode;
#endif
	return uart->init(&cfg);
}

static inline void uart_send(uart_bus_t *uart, const void *frame, int n) {
	const char *p = frame;
	while(n > 0) {
		uart->send(*p ++);
		n --;
	}
}

static inline int uart_recv(uart_bus_t *uart, void *data, int n, int ms) {
	uint8_t *p = data;
	int rx_bytes = 0;
	time_t deadline = time_get(ms);
	for(rx_bytes = 0; rx_bytes < n;) {
		if(time_left(deadline) < 0) break;
		if(uart->poll()) {
			p[rx_bytes] = (uint8_t) uart->recv();
			rx_bytes ++;
		}
	}
	return rx_bytes;
}

static inline void uart_puts(uart_bus_t *uart, const char *str)
{
	while(*str) {
		if(*str == '\n') uart->send('\r');
		uart->send(*str ++);
	}
}

static inline void uart_flush(uart_bus_t *uart) {
	while(uart->poll()) uart->recv();
}

#include "lin.h"
#endif /* __UART_H_ */
