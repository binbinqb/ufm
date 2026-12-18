/*
 * 	miaofng@2022-10-01 initial version
 */

#include "lwip/udp.h"
#include <string.h>
#include "ulp/sys.h"
#include "ulp/net.h"

static void net_echo_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p,
	const ip_addr_t *addr, u16_t port);

void net_echo_udp_init(void)
{
	struct udp_pcb *pcb;
	pcb = udp_new();

	/* Assign to the new pcb a local IP address and a port number */
	/* Using IP_ADDR_ANY allow the pcb to be used by any local interface */
	udp_bind(pcb, IP_ADDR_ANY, NET_PORT_ECHO_SERVER);

	/* Specify the function to be called when a connection is established */
	udp_recv(pcb, net_echo_recv, NULL);
}

static void net_echo_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p,
	const ip_addr_t *addr, u16_t port)
{
	udp_sendto(pcb, p, addr, port);
	/* End of processing, we free the pbuf */
	pbuf_free(p);
}
