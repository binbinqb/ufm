/*
 * 	miaofng@2023-05-26 seprate from console.h
 */
#ifndef __CONSOLE_FIFO_H_
#define __CONSOLE_FIFO_H_

#include "ulp/config.h"
#include "common/circbuf.h"

struct console_s;
//typedef struct console_s console_t;

typedef struct {
	uint16_t rx_fifo_sz; //para, set by caller
	uint16_t tx_fifo_sz; //para, set by caller
	uint16_t tx_timeout_ms; //para, set by caller
	uint16_t tx_bytes;

	//para, set by caller, called when tx overflow or timeout
	union {
		int (*tx)(const uint8_t *data, int bytes);
		int (*etx)(void *priv, const uint8_t *data, int bytes);
	};

	//init by console_register_fifo
	circbuf_t rx_fifo;

	//priv
	uint8_t *tx_fifo;
	time_t tx_timer;

	/*owned by caller, cnsl_fifo will not modify it
	in case of priv is not NULL, etx() will be called
	*/
	void *priv;
} cnsl_fifo_t;

struct console_s* console_register_fifo(
	cnsl_fifo_t *fifo,
	const char *name
);

int console_fifo_fill(
	cnsl_fifo_t *fifo,
	const void *newdat,
	int bytes
);

#if CONFIG_CONSOLE_NET == 1
#include "lwip/tcp.h"
typedef struct {
	struct console_s *console;
	cnsl_fifo_t fifo;
	struct tcp_pcb *pcb_server;
	struct tcp_pcb *pcb_active;
} cnsl_net_t;

cnsl_net_t* console_register_net(
	uint16_t tcp_port,
	const char *name
);

#include "lwip/udp.h"
typedef struct {
	struct console_s *console;
	cnsl_fifo_t fifo;
	struct udp_pcb *pcb_server;
	uint16_t client_port;
	ip_addr_t client_addr;
} cnsl_udp_t;

cnsl_udp_t* console_register_udp(
	uint16_t udp_port,
	const char *name
);
#endif

#if CONFIG_CONSOLE_CAN == 1
#include "ulp/can.h"

typedef struct {
	struct console_s *console;
	cnsl_fifo_t fifo;
	int (*send)(const void *data, int bytes);
} cnsl_can_t;

cnsl_can_t* console_register_can(
	int (*can_send)(const void *data, int bytes),
	const char *name
);
#endif

#endif /*__CONSOLE_FIFO_H_*/
