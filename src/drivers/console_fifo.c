/*
 * 	miaofng@2010 initial version
 */

#include "ulp/sys.h"
#include "ulp/console.h"
#include "shell/shell.h"
#include "ulp/uart.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "intrinsics.h"

int console_fifo_fill(cnsl_fifo_t *fifo, const void *newdat, int bytes)
{
	int ecode = -1;
	circbuf_t *rx_fifo = &fifo->rx_fifo;
	sys_verify(buf_left(rx_fifo) >= bytes);
	buf_push(rx_fifo, newdat, bytes);

	ecode = 0;
error:
	return ecode;
}

static int _cnsl_fifo_send(struct console_s *cnsl, int data)
{
	cnsl_fifo_t *fifo = (cnsl_fifo_t *) cnsl->priv;
	fifo->tx_fifo[fifo->tx_bytes ++] = (uint8_t) data;
	fifo->tx_timer = time_get(fifo->tx_timeout_ms);
	if(fifo->tx_bytes >= fifo->tx_fifo_sz) {
		if(fifo->priv == NULL) fifo->tx(fifo->tx_fifo, fifo->tx_bytes);
		else fifo->etx(fifo->priv, fifo->tx_fifo, fifo->tx_bytes);
		fifo->tx_timer = 0;
		fifo->tx_bytes = 0;
	}
	return 0;
}

static int _cnsl_fifo_recv(struct console_s *cnsl)
{
	cnsl_fifo_t *fifo = (cnsl_fifo_t *) cnsl->priv;
	uint8_t data;
	sys_irq_state_t irq_state1 = sys_irq_save();
	buf_pop(&fifo->rx_fifo, &data, 1);
	sys_irq_restore(irq_state1);
	return data;
}

static int _cnsl_fifo_poll(struct console_s *cnsl)
{
	cnsl_fifo_t *fifo = (cnsl_fifo_t *) cnsl->priv;
	if(fifo->tx_timer) {
		if(time_left(fifo->tx_timer) < 0) {
			if(fifo->priv == NULL) fifo->tx(fifo->tx_fifo, fifo->tx_bytes);
			else fifo->etx(fifo->priv, fifo->tx_fifo, fifo->tx_bytes);
			fifo->tx_timer = 0;
			fifo->tx_bytes = 0;
		}
	}
	return buf_size(&fifo->rx_fifo);
}

static void _cnsl_fifo_init(cnsl_fifo_t *fifo)
{
	fifo->tx_bytes = 0;
	fifo->tx_timer = 0;
	fifo->tx_fifo  = sys_malloc(fifo->tx_fifo_sz);
	sys_assert(fifo->tx_fifo != NULL);
	buf_init(&fifo->rx_fifo, fifo->rx_fifo_sz);
}

console_t* console_register_fifo(cnsl_fifo_t *fifo, const char *name)
{
	_cnsl_fifo_init(fifo);
	console_t console;
	console.name = name;
	console.send = _cnsl_fifo_send;
	console.recv = _cnsl_fifo_recv;
	console.poll = _cnsl_fifo_poll;
	console.priv = (const void *) fifo;
	//console.on_halt_enter = uart->on_halt_enter;
	//console.on_halt_exit = uart->on_halt_exit;
	return console_register(&console);
}

#if CONFIG_CONSOLE_CAN == 1
static int can_cnsl_etx(void *priv, const uint8_t *data, int bytes)
{
	cnsl_can_t *cnsl_can = priv;
	cnsl_can->send(data, bytes);
	return 0;
}

cnsl_can_t* console_register_can(
	int (*can_send)(const void *data, int bytes),
	const char *name
) {
	cnsl_can_t *cnsl_can = sys_malloc(sizeof(cnsl_can_t));
	sys_assert(cnsl_can != NULL);
	memset(cnsl_can, 0x00, sizeof(cnsl_can_t));
	cnsl_can->send = can_send;

	//register cnsl_fifo
	cnsl_can->fifo.rx_fifo_sz = CONFIG_SHELL_LEN_CMD_MAX;
	cnsl_can->fifo.tx_fifo_sz = 8;
	cnsl_can->fifo.tx_timeout_ms = 5;
	cnsl_can->fifo.etx = can_cnsl_etx;
	cnsl_can->fifo.priv = cnsl_can;

	{
		console_t *console = console_register_fifo(&cnsl_can->fifo, name);
		sys_assert(console != NULL);
		cnsl_can->console = console;
	}

	return cnsl_can;
}
#endif
