/**
 *  common virtual console for tcp port xxx
 */

#include <intrinsics.h>
#include "ulp/sys.h"
#include "ulp/nvm.h"
#include "common/circbuf.h"
#include "ulp/console.h"
#include "ulp/net.h"
#include <string.h>
#include "lwip/tcp.h"
#include "shell/cmd.h"

static err_t net_cnsl_accept(void *arg, struct tcp_pcb *pcb, err_t err);
static err_t net_cnsl_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err);

static int net_cnsl_puts(void *priv, const uint8_t *data, int bytes)
{
	cnsl_net_t *cnsl_net = priv;
	if(cnsl_net->pcb_active) {
		while(tcp_write(cnsl_net->pcb_active, data, bytes, TCP_WRITE_FLAG_COPY) != ERR_OK) {
			//overflow? try to resend it ...
			net_update();
		}
	}
	return 0;
}

cnsl_net_t* console_register_net(uint16_t tcp_port, const char *name)
{
	console_t *console;
	cnsl_net_t *cnsl_net = sys_malloc(sizeof(cnsl_net_t));
	sys_assert(cnsl_net != NULL);
	memset(cnsl_net, 0x00, sizeof(cnsl_net_t));

	//register cnsl_fifo
	cnsl_net->fifo.rx_fifo_sz = CONFIG_SHELL_LEN_CMD_MAX;
	cnsl_net->fifo.tx_fifo_sz = 128;
	cnsl_net->fifo.tx_timeout_ms = CONFIG_LWIP_NCPT;
	cnsl_net->fifo.etx = net_cnsl_puts;
	cnsl_net->fifo.priv = cnsl_net;
	console = console_register_fifo(&cnsl_net->fifo, name);
	sys_assert(console != NULL);
	cnsl_net->console = console;

	//tcp server
	cnsl_net->pcb_server = tcp_new();
	tcp_bind(cnsl_net->pcb_server, IP_ADDR_ANY, tcp_port);
	cnsl_net->pcb_server = tcp_listen(cnsl_net->pcb_server);
	sys_assert(cnsl_net->pcb_server != NULL);
	tcp_arg(cnsl_net->pcb_server, cnsl_net);

	tcp_accept(cnsl_net->pcb_server, net_cnsl_accept);
	return cnsl_net;
}

static err_t net_cnsl_accept(void *arg, struct tcp_pcb *pcb, err_t err)
{
	cnsl_net_t *cnsl_net = arg;
	tcp_arg (pcb, cnsl_net);
	tcp_recv(pcb, net_cnsl_recv);
	return ERR_OK;
}

static err_t net_cnsl_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
	cnsl_net_t *cnsl_net = arg;
	if (p != NULL) {
		for(struct pbuf *q = p; q != NULL; q = q->next) {
			console_fifo_fill(&cnsl_net->fifo, q->payload, q->len);
		}

		cnsl_net->pcb_active = pcb;
		tcp_recved(pcb, p->tot_len);
		pbuf_free(p);
	} else if (err == ERR_OK) {
		/* When the pbuf is NULL and the err is ERR_OK, the remote end is closing the connection. */
		/* We free the allocated memory and we close the connection */
		if(cnsl_net->pcb_active == pcb)
			cnsl_net->pcb_active = NULL;
		return tcp_close(pcb);
	}

	return ERR_OK;
}

#include "shell/cmd.h"

static int cmd_whoami_func(int argc, char *argv[])
{
	console_t *cnsl = (console_t *) console_get(NULL);
	cnsl_fifo_t *cnsl_fifo = cnsl->priv;
	cnsl_net_t *cnsl_net = cnsl_fifo->priv;
	struct tcp_pcb *pcb = cnsl_net->pcb_active;
	sprintf(sys_line, "<+0, {'ip_addr':'%s', 'port':%d}",
		ipaddr_ntoa(&pcb->remote_ip),
		pcb->remote_port
	);
	puts(sys_line);
	return 0;
}

const cmd_t cmd_whoami = {"whoami", cmd_whoami_func, "query myself ip_addr"};
DECLARE_SHELL_CMD(cmd_whoami)
