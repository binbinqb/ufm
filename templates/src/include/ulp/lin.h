/*
 *  miaofng@2021-11-27 re-write
 *  - uart based lin driver
 */

#ifndef __LIN_H__
#define __LIN_H__

#include "ulp/uart.h"
#include "linux/list.h"

#define LIN_CODE_BREAK  0x1000
#define LIN_CODE_SYNC 'U' //=0x55

#define LIN_PID_ANY 0xFF /*used to flush all*/
#define LIN_PID_MAX 63
#define LIN_PID_IS_VALID(pid) (pid <= LIN_PID_MAX)

//rx stage
typedef enum {
	LIN_STAGE_INVALID,
	LIN_STAGE_WAIT_BREAK,
	LIN_STAGE_SYNC,
	LIN_STAGE_PID,
	LIN_STAGE_DATA_OR_CKSUM,
	LIN_STAGE_OVER,
} lin_stage_t;

typedef struct {
	uint8_t dlc : 4; //data length 0-8
	uint8_t cst : 1; //1->use enhanced checksum
	uint8_t err : 1; //used by rx, indicates cksum err

	/* over-write mode, used by send only
	- will replace current msg in txq with the same pid
	- msg will not be dropped after send
	*/
	uint8_t ovw : 1;

	uint8_t rx_stage : 4; //reserved for internal algo use
	uint8_t pid;

	union {
		uint8_t frame[9];
		struct {
			uint8_t data[8];
			uint8_t cksum;
		};
	};
} lin_msg_t;

typedef struct {
	uart_cfg_t uart_cfg; //note: must be 1st element!!!
	uart_bus_t *uart;

	//tx/rx message queue
	struct list_head txq;
	struct list_head rxq;

	/*introduced to avoid free() inside isr
	also mq could be reused to avoid malloc/free too frequently*/
	struct list_head free;

	//to avoid memory be exhausted
	int8_t txq_sz;
	int8_t rxq_sz;
	int8_t free_sz;

	#define LIN_RX_TIMEOUT_MS_DEF 10
	uint8_t rx_timeout_ms; //for lin frame length detection

	//rx fifo & state machine
	uint8_t filter[8]; //1 -> allow, id range: 0-63
	lin_msg_t rx_msg_fifo[2]; //dual rx fifo
	lin_msg_t *rx_msg_busy;
	lin_msg_t *rx_msg_over;
	lin_msg_t *rx_msg_idle;
} lin_bus_t;

/*note: lin_bus_t must be pre-allocated before lin_init() call*/
int lin_init(lin_bus_t *lin, uart_bus_t *uart, int baud);
int lin_filt(lin_bus_t *lin, uint8_t *filter); //filter is a bitmask of 64 pid
int lin_send(lin_bus_t *lin, const lin_msg_t *msg); //add a msg to txq
int lin_recv(lin_bus_t *lin, lin_msg_t *msg); //fetch a msg from rxq
int lin_sync(lin_bus_t *lin, uint8_t pid); //used by master only

void lin_flush_tx(lin_bus_t *lin, uint8_t tx_pid);
void lin_flush_rx(lin_bus_t *lin, uint8_t rx_pid);

//hw i/f routines
uint8_t lin_bus_pid(uint8_t pid);
int lin_bus_sync(uart_bus_t *uart, uint8_t pid); //pid should < 64

uint8_t lin_bus_cksum(const void *data, int n); //only support classic cksum
uint8_t lin_bus_cksum_msg(const lin_msg_t *msg); //with enhanced cksum support

uint8_t lin_bus_send(uart_bus_t *uart, const void *data, int n); //only support classic cksum
uint8_t lin_bus_send_msg(uart_bus_t *uart, const lin_msg_t *msg); //with enhanced cksum support

#endif
