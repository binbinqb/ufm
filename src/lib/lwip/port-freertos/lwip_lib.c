/*
 * miaofng@2018 initial version
 * base on ST's demo: netconf.c, stm32f4x7_eth_bsp.c
 *
 */

#include "ulp/sys.h"
#include "ethernetif.h"
#include "lwip/tcpip.h"
#if CONFIG_LWIP_UDPECHO == 1
#include "udpecho.h"
#endif

int errno = 0;
struct netif xnetif;

__weak int lwip_addr_init(ip_addr_t *addr, ip_addr_t *mask, ip_addr_t *gate)
{
	return -1;
}

void lwip_lib_Init(void)
{
	ip4_addr_t ipaddr;
	ip4_addr_t netmask;
	ip4_addr_t gw;

	/* Create tcp_ip stack thread */
	tcpip_init( NULL, NULL );

	/* IP address setting */
	ipaddr_aton(CONFIG_LWIP_IPADDR, &ipaddr);
	ipaddr_aton(CONFIG_LWIP_NETMASK, &netmask);
	ipaddr_aton(CONFIG_LWIP_GATEWAY, &gw);
	lwip_addr_init(&ipaddr, &netmask, &gw);
	printf("lwip: addr = %s\n", ipaddr_ntoa(&ipaddr));
	printf("lwip: mask = %s\n", ipaddr_ntoa(&netmask));
	printf("lwip: gate = %s\n", ipaddr_ntoa(&gw));

	/* - netif_add(struct netif *netif, ip4_addr_t *ipaddr,
	ip4_addr_t *netmask, ip4_addr_t *gw,
	void *state, err_t (* init)(struct netif *netif),
	err_t (* input)(struct pbuf *p, struct netif *netif))

	Adds your network interface to the netif_list. Allocate a struct
	netif and pass a pointer to this structure as the first argument.
	Give pointers to cleared ip_addr structures when using DHCP,
	or fill them with sane numbers otherwise. The state pointer may be NULL.

	The init function pointer must point to a initialization function for
	your ethernet netif interface. The following code illustrates it's use.*/
	netif_add(&xnetif, &ipaddr, &netmask, &gw, NULL, &ethernetif_init, &tcpip_input);

	/*  Registers the default network interface.*/
	netif_set_default(&xnetif);

	netif_set_link_up(&xnetif);
	netif_set_up(&xnetif);

#if CONFIG_LWIP_UDPECHO == 1
	udpecho_init();
#endif
}

void lwip_lib_Update(void)
{
}

DECLARE_LIB(lwip_lib_Init, lwip_lib_Update)

/**
 *  cmds
 */

#include "shell/cmd.h"

#ifdef CONFIG_CMD_PING
#include "ping.h"
static ip_addr_t ip;
static int cmd_ping_func(int argc, char *argv[])
{
	if(argc > 1) {
		ipaddr_aton(argv[1], &ip);
		ping_init(&ip);
	}
	return 0;
}

const cmd_t cmd_ping = {"ping", cmd_ping_func, "tcp/ip ping cmd"};
DECLARE_SHELL_CMD(cmd_ping)
#endif
