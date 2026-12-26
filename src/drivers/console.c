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

static console_t *cnsl; /*current console*/
#if CONFIG_CONSOLE_MULTI == 1
static console_t *cnsl_head = NULL;
#endif

static int _cnsl_uart_send(struct console_s *cnsl, int data)
{
	uart_bus_t *uart = (uart_bus_t *) cnsl->priv;
	return uart->send(data);
}

static int _cnsl_uart_recv(struct console_s *cnsl)
{
	uart_bus_t *uart = (uart_bus_t *) cnsl->priv;
	return uart->recv();
}

static int _cnsl_uart_poll(struct console_s *cnsl)
{
	uart_bus_t *uart = (uart_bus_t *) cnsl->priv;
	return uart->poll();
}

console_t *console_register_uart(uart_bus_t *uart, const char *name)
{
	uart_cfg_t cfg = UART_CFG_DEF;
	console_t console = {0};

	if (uart == NULL || name == NULL) {
		return NULL;
	}
	if (uart->init == NULL || uart->send == NULL) {
		return NULL;
	}
	if (uart->recv == NULL || uart->poll == NULL) {
		return NULL;
	}

	/* 串口没有启动时，后续日志不能再访问它的发送寄存器。 */
	cfg.baud = CONFIG_CONSOLE_BAUD;
	if (uart->init(&cfg) != 0) {
		return NULL;
	}

	console.name = name;
	console.send = _cnsl_uart_send;
	console.recv = _cnsl_uart_recv;
	console.poll = _cnsl_uart_poll;
	console.priv = uart;
	return console_register(&console);
}

void console_Init(void)
{
	cnsl = NULL;
#if CONFIG_CONSOLE_MULTI == 1
	cnsl_head = NULL;
#endif

#if CONFIG_CONSOLE_UART2 == 1
	cnsl = console_register_uart(&uart2, "UART2");
#if CONFIG_LIB_SHELL == 1
	if (cnsl != NULL) {
		shell_register(cnsl, CONFIG_SHELL_LEN_CMD_MAX, CONFIG_SHELL_LEN_HIS_MAX);
	}
#endif
#endif
}

void console_on_halt_enter(void)
{
	for(int i = 0;; i ++) {
		const char *name = console_enum(i);
		if(name == NULL) break;

		console_t *console = console_get(name);
		if(console->on_halt_enter != NULL) console->on_halt_enter();
	}
}

void console_on_halt_exit(void)
{
	uart_cfg_t cfg = UART_CFG_DEF;
	cfg.baud = CONFIG_CONSOLE_BAUD;
	for(int i = 0;; i ++) {
		const char *name = console_enum(i);
		if(name == NULL) break;

		console_t *console = console_get(name);
		if(console->on_halt_exit != NULL) console->on_halt_exit(&cfg);
	}
}

int console_putch(char c)
{
	//sys_assert(cnsl != NULL);
	if(cnsl) cnsl->send(cnsl, c);
	return 0;
}

int console_getch(void)
{
	if (cnsl == NULL) {
		return EOF;
	}
	int c = 0;
	time_t deadline = time_get(100);
	while(time_left(deadline) > 0) {
		if(console_IsNotEmpty()) {
			c = cnsl->recv(cnsl);
			break;
		}
	}
	return c;
}

void console_flush(void)
{
	while (console_IsNotEmpty()) {
		console_getch();
	}
}

int console_putchar(char c)
{
	//sys_assert(cnsl != NULL);
	if(c == '\n') {
		console_putch('\r');
	}
	console_putch(c);
	return 0;
}

int console_getchar(void)
{
	int ret = console_getch();
	if (ret == EOF) {
		return EOF;
	}
	console_putch((char) ret);
	return ret;
}

int console_IsNotEmpty(void)
{
	//sys_assert(cnsl != NULL);
	int n = 0;
	if(cnsl) n = cnsl -> poll(cnsl);
	return n;
}

console_t * console_register(console_t *console_to_register)
{
	console_t *console = (console_t *) sys_malloc(sizeof(console_t));
	sys_assert(console != NULL);

	memcpy(console, console_to_register, sizeof(console_t));
#if CONFIG_LIB_SHELL == 1
	console->shell = NULL;
#endif
#if CONFIG_CONSOLE_MULTI == 1
	console->next = NULL;
	if(cnsl_head == NULL) cnsl_head = console;
	else {
		const char *name_of_last_cnsl = NULL;
		for(int idx = 0;; idx ++) {
			const char *name = console_enum(idx);
			if(name != NULL) name_of_last_cnsl = name;
			else break;
		}

		console_t * console_last = console_get(name_of_last_cnsl);
		sys_assert(console_last != NULL);
		console_last -> next = console;
	}
#endif
	return console;
}

int console_unregister(const char *name)
{
	console_t *console_to_unregister = console_get(name);
	sys_assert(console_to_unregister != NULL);

#if CONFIG_LIB_SHELL == 1
	if(console_to_unregister->shell != NULL) {
		shell_free(console_to_unregister->shell);
		console_to_unregister->shell = NULL;
	}
#endif

#if CONFIG_CONSOLE_MULTI == 1
	for(int idx = 0; ; idx ++) {
		const char *name = console_enum(idx);
		if(name == NULL) break;
		console_t *console = console_get(name);
		sys_assert(console != NULL);

		if(console->next == console_to_unregister) {
			console->next = console_to_unregister -> next;
			break;
		}
	}
#endif

	if(cnsl == console_to_unregister) cnsl = NULL;
	sys_free(console_to_unregister);
	return 0;
}

const char *console_enum(int idx)
{
	console_t *console = (idx == 0) ? cnsl : NULL;

#if CONFIG_CONSOLE_MULTI == 1
	console = cnsl_head;
	for(int i = 0; i < idx; i ++) {
		if(console != NULL) console = console->next;
		else {
			console = NULL;
			break;
		}
	}
#endif

	const char *name = NULL;
	if(console != NULL) name = console->name;
	return name;
}

console_t* console_get(const char *name)
{
	console_t *console = cnsl;

	if(name != NULL) {
#if CONFIG_CONSOLE_MULTI == 1
		console = cnsl_head;
		while(console != NULL) {
			if(!strcmp(name, console->name)) {
				break;
			}
			console = console->next;
		}
#endif
	}

	return console;
}

console_t* console_select(console_t *console)
{
	console_t *cnsl_last = cnsl;
	cnsl = console;
	return cnsl_last;
}
