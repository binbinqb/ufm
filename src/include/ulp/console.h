/* console.h
 * 	miaofng@2009 initial version
 */
#ifndef __CONSOLE_H_
#define __CONSOLE_H_

#include "ulp/config.h"
#include "ulp/uart.h"

//#if CONFIG_CONSOLE_FIFO == 1
#include "ulp/console_fifo.h"
//#endif

typedef struct uart_cfg_s console_cfg_t;

struct shell_s;

typedef struct console_s {
	const char *name;
	void (*on_halt_enter)(void);
	void (*on_halt_exit)(const console_cfg_t *cfg);
	int (*send)(struct console_s *cnsl, int data);
	int (*recv)(struct console_s *cnsl);
	int (*poll)(struct console_s *cnsl); //return how many chars left in the rx buffer

//#if CONFIG_LIB_SHELL == 1
	struct shell_s *shell;
//#endif

#if CONFIG_CONSOLE_MULTI == 1
	struct console_s *next;
#endif

	const void *priv;
} console_t;

console_t* console_register(console_t *);
int console_unregister(const char *name);

/**
 * @brief Register a UART console after the port starts successfully.
 * @param[in] uart Persistent UART interface with init, send, recv and poll.
 * @param[in] name Persistent console name.
 * @return Registered console, or NULL for invalid input or UART startup failure.
 */
console_t *console_register_uart(uart_bus_t *uart, const char *name);

//return NULL if console @ idx not exist
const char *console_enum(int idx);
console_t* console_get(const char *name);
console_t* console_select(console_t *); //return last console

void console_Init(void);

void console_close(void); //for low-power purpose
/** @return Zero if accepted, negative if unavailable, full or timed out. */
int console_putch(char c);
/** @return EOF if the console is unavailable, 0 on timeout, or the received character. */
int console_getch(void);
/** @return Zero if accepted, negative on failure, including partial CR/LF output. */
int console_putchar(char c);
/** @return Same as console_getch(), with local echo when a console is available. */
int console_getchar(void);

int console_IsNotEmpty(void);
void console_flush(void);

void console_on_halt_enter(void);
void console_on_halt_exit(void);

#if CONFIG_CONSOLE_BRIDGE == 1
void console_update(void);
void console_bridge(console_t *x, console_t *y);
#endif

#endif /*__CONSOLE_H_*/
