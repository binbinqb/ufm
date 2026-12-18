/**
 *  miaofng@2022-05-17 initial version
 *  port from wch evt board
 */

#ifndef __ISPNET_H__
#define __ISPNET_H__

#include "CH57xNET.H"

#define PORT_UART 2000
#define PORT_CTRL 3000

#define CTRL_CMD_FIFO_SZ 128
#define CTRL_ACK_FIFO_SZ 128

#define ispnet_mac MACAddr
extern uint8_t MACAddr[];

extern uint8_t ispnet_ip[];
extern uint8_t ispnet_gw[];
extern uint8_t ispnet_nm[];
extern uint8_t ispnet_host[];

extern SOCK_INF *sock_ctrl;
extern SOCK_INF *sock_uart;
extern SOCK_INF *sock_udp;

enum {
	NET_WAIT_LINK,
	NET_READY,
};

void net_isr_10ms(void);
void net_init(void);
void net_update(void);

void net_on_recv(SOCK_INF *sock, uint8_t *data, int n);
void net_send(SOCK_INF *sock, uint8_t *data, int n);

#endif