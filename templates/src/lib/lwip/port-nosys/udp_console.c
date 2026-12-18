/**
 *  virtual tcp/udp console
 *  port_cnsl: 2000 tcp
 *  port_ctrl: 3000 udp
 */

#include <intrinsics.h>
#include "ulp/sys.h"
#include "ulp/nvm.h"
#include "common/circbuf.h"
#include "ulp/console.h"
#include "ulp/net.h"
#include <string.h>
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "cJSON.h"
#include "shell/cmd.h"
//#include "lwip/ip_addr.h"

static struct netif *ispnet_netif = NULL;

static void udp_cnsl_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p,
	const ip_addr_t *addr, u16_t port);

static int udp_cnsl_send(void *priv, const uint8_t *data, int bytes)
{
	int ecode = -1;
	struct pbuf *p_out = NULL;
	cnsl_udp_t *cnsl_udp = priv;

	sys_verify(cnsl_udp->client_port != 0);
	p_out = pbuf_alloc(PBUF_TRANSPORT, bytes, PBUF_RAM);
	sys_verify(p_out != NULL);
	memcpy(p_out->payload, data, bytes);
	while(udp_sendto(
		cnsl_udp->pcb_server,
		p_out,
		&cnsl_udp->client_addr,
		cnsl_udp->client_port
	) != ERR_OK) {
		//overflow? try to resend it ...
		net_update();
	}

	ecode = 0;
error:
	if(p_out) pbuf_free(p_out);
	return ecode;
}

cnsl_udp_t* console_register_udp(uint16_t udp_port, const char *name)
{
	console_t *console;
	cnsl_udp_t *cnsl_udp = sys_malloc(sizeof(cnsl_udp_t));
	sys_assert(cnsl_udp != NULL);
	memset(cnsl_udp, 0x00, sizeof(cnsl_udp_t));

	//register cnsl_fifo
	cnsl_udp->fifo.rx_fifo_sz = CONFIG_SHELL_LEN_CMD_MAX; //MAC_MTU
	cnsl_udp->fifo.tx_fifo_sz = 256;
	cnsl_udp->fifo.tx_timeout_ms = CONFIG_LWIP_NCPT; //10
	cnsl_udp->fifo.etx = udp_cnsl_send;
	cnsl_udp->fifo.priv = cnsl_udp;
	console = console_register_fifo(&cnsl_udp->fifo, name);
	sys_assert(console != NULL);
	cnsl_udp->console = console;

	ispnet_netif = netif_find(NETIF_NAME_DEFAULT);
	sys_assert(ispnet_netif);

	//udp server
	cnsl_udp->pcb_server = udp_new();
	udp_bind(cnsl_udp->pcb_server, IP_ADDR_ANY, udp_port);
	udp_recv(cnsl_udp->pcb_server, udp_cnsl_recv, cnsl_udp);
	return cnsl_udp;
}

static void udp_cnsl_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p,
	const ip_addr_t *addr, u16_t port)
{
	cnsl_udp_t *cnsl_udp = arg;
	char  *json = NULL;
	cJSON *jcmd = NULL;
	cJSON *node = NULL;

	int bytes = 0;
	json = sys_malloc(p->tot_len);
	sys_verify(json != NULL);
	for(struct pbuf *q = p; q != NULL; q = q->next) {
		memcpy(&json[bytes], q->payload, q->len);
		bytes += q->len;
	}

	jcmd = cJSON_Parse(json);
	sys_verify(jcmd != NULL);

	if(cJSON_HasObjectItem(jcmd, "hostname")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "hostname"));
		sys_verify(cJSON_IsString(node));
		sys_verify(!strcmp(node->valuestring, netif_get_hostname(ispnet_netif)));
	}

	if(cJSON_HasObjectItem(jcmd, "hw_addr")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "hw_addr"));
		sys_verify(cJSON_IsString(node));
		sys_verify(!strcmp(node->valuestring, hwaddr_ntoa(ispnet_netif->hwaddr)));
	}

	if(cJSON_HasObjectItem(jcmd, "ip_addr")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "ip_addr"));
		sys_verify(cJSON_IsString(node));
		sys_verify(!strcmp(node->valuestring, ip4addr_ntoa(&ispnet_netif->ip_addr)));
	}

	if(cJSON_HasObjectItem(jcmd, "cmd")) {
		sys_verify(node = cJSON_GetObjectItem(jcmd, "cmd"));
		sys_verify(cJSON_IsString(node));

		{
			const char *cmdline = node->valuestring;
			console_fifo_fill(&cnsl_udp->fifo, cmdline, strlen(cmdline));

			//select current salve as active client
			ip_addr_copy(cnsl_udp->client_addr, *addr);
			cnsl_udp->client_port = port;
		}
	}

error:
	if(json) sys_free(json);
	if(jcmd) cJSON_Delete(jcmd);
	pbuf_free(p);
}
