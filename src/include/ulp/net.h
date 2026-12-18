/**
* this file is used to provide net stack i/f func
*
* miaofng@2022-06-30 initial version
*
*/

#ifndef __ULP_NET_H_
#define __ULP_NET_H_

#include "ulp/mac.h"

enum {
	/*ports for ispnet server
	tcp: 2000/3000
	udp: 3000(2000 is for broadcast)
	*/
	NET_PORT_ISPNET_UART = 2000,
	NET_PORT_ISPNET_CTRL = 3000,
	NET_PORT_ISPNET_ECHO, /*optional*/

	/*ports for echo server
	tcp: 3300
	udp: 3300
	*/
	NET_PORT_ECHO_SERVER = 3300,

	NET_PORT_BROADCAST = 2000, //udp
};

#define NETIF_NAME_DEFAULT "en1"

void net_init(void);
void net_update(void);
int net_set_ip_addr(const char *ip_addr);
int net_broadcast(const void *data, int bytes);

/*app - echo*/
void net_echo_tcp_init(void);
void net_echo_udp_init(void);

char *hwaddr_ntoa(uint8_t *hwaddr);

#endif /*__ULP_LWIP_H_*/
