/*
 * 	dusk@2010 initial version
 */

#include "lwip/tcp.h"
#include <string.h>
#include "ulp/sys.h"
#include "ulp/net.h"

#define GREETING "welcome to echo server!\r\n"

static err_t net_echo_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err);
static err_t net_echo_accept(void *arg, struct tcp_pcb *pcb, err_t err);
static void net_echo_conn_err(void *arg, err_t err);

void net_echo_tcp_init(void)
{
	struct tcp_pcb *pcb;
	pcb = tcp_new();

	/* Assign to the new pcb a local IP address and a port number */
	/* Using IP_ADDR_ANY allow the pcb to be used by any local interface */
	tcp_bind(pcb, IP_ADDR_ANY, NET_PORT_ECHO_SERVER);

	/*
	* Set the state of the connection to be LISTEN, which means that it
	* is able to accept incoming connections. The protocol control block
	* is reallocated in order to consume less memory. Setting the
	* connection to LISTEN is an irreversible process.
	* When an incoming connection is accepted, the function specified with
	* the tcp_accept() function will be called. The pcb has to be bound
	* to a local port with the tcp_bind() function.
	*
	* The tcp_listen() function returns a new connection identifier, and
	* the one passed as an argument to the function will be
	* deallocated. The reason for this behavior is that less memory is
	* needed for a connection that is listening, so tcp_listen() will
	* reclaim the memory needed for the original connection and allocate a
	* new smaller memory block for the listening connection.
	*
	* tcp_listen() may return NULL if no memory was available for the
	* listening connection. If so, the memory associated with the pcb
	* passed as an argument to tcp_listen() will not be deallocated.
	*
	* The backlog limits the number of outstanding connections
	* in the listen queue to the value specified by the backlog argument.
	* To use it, your need to set TCP_LISTEN_BACKLOG=1 in your lwipopts.h.
	*/
	pcb = tcp_listen(pcb);
	sys_assert(pcb != NULL);

	/* Specify the function to be called when a connection is established */
	tcp_accept(pcb, net_echo_accept);
}

static err_t net_echo_accept(void *arg, struct tcp_pcb *pcb, err_t err)
{
	/* Tell LwIP to associate this structure with this connection. */
	tcp_arg(pcb, mem_malloc(100));

	/* Configure LwIP to use our call back functions. */
	tcp_err(pcb, net_echo_conn_err);
	tcp_recv(pcb, net_echo_recv);

	/* Send out the first message */
	tcp_write(pcb, GREETING, strlen(GREETING), 1);
	return ERR_OK;
}

static void net_echo_conn_err(void *arg, err_t err)
{
	char *data;
	data = (char *)arg;

	mem_free(data);
}

static err_t net_echo_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
	struct pbuf *q;
	uint8_t *c, *recv = (uint8_t *)arg;
	int i, j = 0;

	/* We perform here any necessary processing on the pbuf */
	if (p != NULL) {
		/* We call this function to tell the LwIp that we have processed the data */
		/* This lets the stack advertise a larger window, so more data can be received*/
		tcp_recved(pcb, p->tot_len);

		/* Check the name if NULL, no data passed, return withh illegal argument error */
		if(!recv) {
			pbuf_free(p);
			return ERR_ARG;
		}

		for(q = p; q != NULL; q = q->next) {
			c = q->payload;
			for(i=0; i<q->len; i++) {
				recv[j ++] = c[i];
			}
		}

		tcp_write(pcb, recv, p->tot_len, TCP_WRITE_FLAG_COPY);

		/* End of processing, we free the pbuf */
		pbuf_free(p);
	} else if (err == ERR_OK) {
		/* When the pbuf is NULL and the err is ERR_OK, the remote end is closing the connection. */
		/* We free the allocated memory and we close the connection */
		mem_free(recv);
		return tcp_close(pcb);
	}

	return ERR_OK;
}
