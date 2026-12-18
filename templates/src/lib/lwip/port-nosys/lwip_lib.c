/*
 * 	miaofng@2022-06-30 initial version
 */
#include "lwipopts.h"
#include "lwip/memp.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/timeouts.h"
#include "netif/etharp.h"
#include "lwip/dhcp.h"
#include "lwip/init.h"
#include "ulp/nvm.h"
#include "shell/shell.h"
#include "ulp/console.h"

#include "ethernetif.h"
#include <string.h>

#include "ulp/sys.h"
#include "ulp/net.h"

static struct netif netif;
static uint16_t net_broadcast_port_aux = 0;

//customizable host name
static char net_hostname[16] __nvm = {
	'I', 'S', 'P', 'N', 'E', 'T',
};

static ip4_addr_t net_ip_addr __nvm = IPADDR4_INIT(IPADDR_ANY);
static ip4_addr_t net_netmask __nvm = IPADDR4_INIT(IPADDR_ANY);
static ip4_addr_t net_gateway __nvm = IPADDR4_INIT(IPADDR_ANY);

static struct udp_pcb *pcb_udp_broadcast = NULL;

int net_set_ip_addr(const char *ip)
{
	int ecode = -1;
	ip_addr_t ip_addr;
	ip_addr_copy(ip_addr, net_ip_addr);
	if(ip) sys_verify(ip4addr_aton(ip, &ip_addr));
	netif_set_ipaddr(&netif, &ip_addr);

	ecode = 0;
error:
	return ecode;
}

void net_init(void)
{
	ip4_addr_t ip_addr;
	ip4_addr_t netmask;
	ip4_addr_t gateway;

	sys_assert(ip4addr_aton(CONFIG_LWIP_IP, &ip_addr));
	sys_assert(ip4addr_aton(CONFIG_LWIP_NM, &netmask));
	sys_assert(ip4addr_aton(CONFIG_LWIP_GW, &gateway));

	lwip_init();
	memset(&netif, 0x00, sizeof(netif));
	netif_add(
		&netif,
		&ip_addr,
		&netmask,
		&gateway,
		NULL, /*opaque data passed to the new netif*/
		&ethernetif_init, /*netif_init_fn*/
		&ethernet_input /*netif_input_fn*/
	);

	netif_set_hostname(&netif, CONFIG_BOARD_NAME);
	netif_set_default(&netif);
	if(1) { //(netif_is_link_up(&netif)) {
		netif_set_up(&netif);
	}
	else {
		netif_set_down(&netif);
	}

	//changed to the ip stored in nvm
	if(!nvm_is_null()) {
		int failed = 0;
		failed |= ip4_addr_isany(&net_ip_addr);
		failed |= ip4_addr_isany(&net_netmask);
		if(!failed) {
			netif_set_addr(
				&netif,
				&net_ip_addr,
				&net_netmask,
				&net_gateway
			);
		}

		if(strlen(net_hostname) > 0) {
			netif_set_hostname(
				&netif,
				net_hostname
			);
		}
	}

	//sync nvm var with netif real info
	strcpy(net_hostname, netif_get_hostname(&netif));
	ip_addr_copy(net_ip_addr, netif.ip_addr);
	ip_addr_copy(net_netmask, netif.netmask);
	ip_addr_copy(net_gateway, netif.gw);

#if CONFIG_LWIP_DHCP == 1
	dhcp_start(&netif);
	#define DHCP_TIMEOUT_MS 15000
	time_t deadline = time_get(DHCP_TIMEOUT_MS);
	while(time_left(deadline) > 0) {
		net_update();
		if(dhcp_supplied_address(&netif)) {
			printf("GOT IP: '%s' in %d mS\n", ipaddr_ntoa(&netif.ip_addr), DHCP_TIMEOUT_MS-time_left(deadline));
			break;
		}
	}
#endif

	/* Initilaize the applications */
	pcb_udp_broadcast = udp_new();
	sys_assert(pcb_udp_broadcast != NULL);
	ip_set_option(pcb_udp_broadcast, SOF_BROADCAST);
	udp_bind(pcb_udp_broadcast, IP_ADDR_ANY, NET_PORT_BROADCAST);

#if CONFIG_NET_ISPNET == 1
	{ //udp
		cnsl_udp_t *cnsl_udp;
		cnsl_udp = console_register_udp(NET_PORT_ISPNET_CTRL, "UDP_CTRL");
		shell_register_net(cnsl_udp);
	}

	{ //tcp
		cnsl_net_t *cnsl_tcp;
		cnsl_tcp = console_register_net(NET_PORT_ISPNET_UART, "TCP_UART");
		shell_register_net(cnsl_tcp);
		cnsl_tcp = console_register_net(NET_PORT_ISPNET_CTRL, "TCP_CTRL");
		shell_register_net(cnsl_tcp);
	}
#endif

#if CONFIG_NET_ECHO == 1
	net_echo_tcp_init();
	net_echo_udp_init();
#endif

#ifdef CONFIG_NET_HTTPD
	httpd_init();
#endif
}

void net_update(void)
{
	ethernetif_input(&netif);
	sys_check_timeouts();
}

int net_broadcast_set_aux(uint16_t udp_port)
{
	net_broadcast_port_aux = udp_port;
}

void _net_broadcast(const void *data, int bytes, uint16_t udp_port)
{
	struct pbuf *p_out = pbuf_alloc(PBUF_TRANSPORT, bytes, PBUF_RAM);
	sys_verify(p_out != NULL);
	memcpy(p_out->payload, data, bytes);

	udp_sendto(
		pcb_udp_broadcast,
		p_out,
		IP_ADDR_BROADCAST,
		udp_port
	);

error:
	if(p_out) pbuf_free(p_out);
}

int net_broadcast(const void *data, int bytes)
{
	_net_broadcast(data, bytes, NET_PORT_BROADCAST);
	_net_broadcast(data, bytes, net_broadcast_port_aux);
	return 0;
}

char *hwaddr_ntoa(uint8_t *hwaddr) {
	static char str[18];
	sprintf(str, "%02X:%02X:%02X:%02X:%02X:%02X",
		hwaddr[0],
		hwaddr[1],
		hwaddr[2],
		hwaddr[3],
		hwaddr[4],
		hwaddr[5]
	);
	return str;
}

#if CONFIG_LIB_SHELL == 1
#include "shell/cmd.h"
static int cmd_hostname_func(int argc, char *argv[])
{
	const char *emsg = CMD_ERR_CNDS;
	sys_verify(&netif != NULL);
	emsg = CMD_ERR_PARA;

	if(argc > 1) {
		sys_verify(strlen(net_hostname) > 0);
		strcpy(net_hostname, argv[1]);
		netif_set_hostname(&netif, net_hostname);
		nvm_save();
	}
	else {
		printf("<+0, %s\n",
			netif_get_hostname(&netif)
		);
		return 0;
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
	return 0;
}

DECLARE_CMD(cmd_hostname) = {"hostname", cmd_hostname_func, "set/get hostname"};

static int cmd_ifconfig_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"ifconfig                 list ip info runtime\n"
		"ifconfig nvm             list ip settings of nvm\n"
		"ifconfig 192.168.1.200\n"
		"ifconfig 192.168.1.200 255.255.255.0\n"
		"ifconfig 192.168.1.200 255.255.255.0 192.168.1.1\n"
	};

	const char *emsg = CMD_ERR_CNDS;
	ip4_addr_t temp;
	sys_verify(&netif != NULL);
	emsg = CMD_ERR_PARA;

	switch(argc) {
	case 4: //parse - gateway
		emsg = CMD_ERR_PARA_OF(gateway);
		sys_verify(ip4addr_aton(argv[3], &temp));
		ip_addr_copy(net_gateway, temp);
	case 3:
		emsg = CMD_ERR_PARA_OF(netmask);
		sys_verify(ip4addr_aton(argv[2], &temp));
		ip_addr_copy(net_netmask, temp);
	case 2:
		if(!strcmp(argv[1], "help")) {
			printf("%s", usage);
			return 0;
		}
		if(!strcmp(argv[1], "nvm")) {
			printf("<+0, {");
			printf("'ip_addr':'%s', ", ipaddr_ntoa(&net_ip_addr));
			printf("'netmask':'%s', ", ipaddr_ntoa(&net_netmask));
			printf("'gateway':'%s', ", ipaddr_ntoa(&net_gateway));
			printf("'hw_addr':'%s'", hwaddr_ntoa(netif.hwaddr));
			printf("}\n");
			return 0;
		}
		emsg = CMD_ERR_PARA_OF(ip_addr);
		sys_verify(ip4addr_aton(argv[1], &temp));
		ip_addr_copy(net_ip_addr, temp);
		nvm_save();
		netif_set_addr(
			&netif,
			&net_ip_addr,
			&net_netmask,
			&net_gateway
		);
		break;

	default:
		printf("<+0, {");
		printf("'ip_addr':'%s', ", ipaddr_ntoa(&netif.ip_addr));
		printf("'netmask':'%s', ", ipaddr_ntoa(&netif.netmask));
		printf("'gateway':'%s', ", ipaddr_ntoa(&netif.gw));
		printf("'hw_addr':'%s'", hwaddr_ntoa(netif.hwaddr));
		printf("}\n");
		return 0;
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

DECLARE_CMD(cmd_ifconfig) = {"ifconfig", cmd_ifconfig_func, "set/get ip msk gateway"};
#endif
