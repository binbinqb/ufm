/*
 * Copyright (c) 2001-2004 Swedish Institute of Computer Science.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 * 3. The name of the author may not be used to endorse or promote products
 *    derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT
 * SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
 * OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING
 * IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
 * OF SUCH DAMAGE.
 *
 * This file is part of the lwIP TCP/IP stack.
 *
 * Author: Adam Dunkels <adam@sics.se>
 *
 */

/*
 * This file is a skeleton for developing Ethernet network interface
 * drivers for lwIP. Add code to the low_level functions and do a
 * search-and-replace for the word "ethernetif" to replace it with
 * something that better describes your network interface.
 */

#include "lwip/opt.h"
#include "lwip/def.h"
#include "lwip/mem.h"
#include "lwip/pbuf.h"
#include "lwip/sys.h"
#include <lwip/stats.h>
#include <lwip/snmp.h>
#include "netif/etharp.h"
#include "ethernetif.h"
#include "ulp/mac.h"
#include "ulp/sys.h"
#include "ulp/net.h"

/* Define those to better describe your network interface. */
#define IFNAME0 'e'
#define IFNAME1 'n'

/*default mac addr, maybe changed by mac driver*/
#define MAC_ADDR_BYTE0	0XA4
#define MAC_ADDR_BYTE1	0XBA
#define MAC_ADDR_BYTE2	0XDB
#define MAC_ADDR_BYTE3	0XEE
#define MAC_ADDR_BYTE4	0X5E
#define MAC_ADDR_BYTE5	0X38

int lock = 0;
static int eth_trylock(struct netif *netif)
{
	if(lock) {
		//printf("lock = %d\n", lock);
		return -1;
	}
	return 0;
}

static void eth_lock(struct netif *netif)
{
	lock ++;
}

/*note: exti must be configured as edge trigged*/
static void eth_unlock(struct netif *netif)
{
	if(lock > 1) { // isr occurs during lock
		ethernetif_input(netif);
	}
	lock = 0;
}

/**
 * This function should be called when a packet is ready to be read
 * from the interface. It uses the function low_level_input() that
 * should handle the actual reception of bytes from the network
 * interface. Then the type of the received packet is determined and
 * the appropriate input function is called.
 *
 * @param netif the lwip network interface structure for this ethernetif
 */
void ethernetif_input(struct netif *netif)
{
	if(eth_trylock(netif)) { //fail
		return;
	}
	eth_lock(netif);
	struct pbuf *p = mac_low_level_input(netif);
	while( p != NULL ) {
		netif -> input(p, netif);
		p = mac_low_level_input(netif);
	}
	eth_unlock(netif);
}

err_t ethernetif_output(struct netif *netif, struct pbuf *p)
{
	eth_lock(netif);
	err_t ret = mac_low_level_output(netif, p);
	eth_unlock(netif);
	return ret;
}

/**
 * Should be called at the beginning of the program to set up the
 * network interface. It calls the function low_level_init() to do the
 * actual setup of the hardware.
 *
 * This function should be passed as a parameter to netif_add().
 *
 * @param netif the lwip network interface structure for this ethernetif
 * @return ERR_OK if the loopif is initialized
 *         ERR_MEM if private data couldn't be allocated
 *         any other err_t on error
 */
err_t
ethernetif_init(struct netif *netif)
{
	struct mac_ethernetif_t *mac_ethernetif = NULL;
	LWIP_ASSERT("netif != NULL", (netif != NULL));

	if(sizeof(mac_ethernetif_t) > 0) {
		mac_ethernetif = mem_malloc(sizeof(mac_ethernetif_t));
		if (mac_ethernetif == NULL) {
			LWIP_DEBUGF(NETIF_DEBUG, ("ethernetif_init: out of memory\n"));
			return ERR_MEM;
		}
	}

#if LWIP_NETIF_HOSTNAME
	/* Initialize interface hostname */
	netif->hostname = "lwip";
#endif /* LWIP_NETIF_HOSTNAME */

	/*
	* Initialize the snmp variables and counters inside the struct netif.
	* The last argument should be replaced with your link speed, in units
	* of bits per second.
	*/
	NETIF_INIT_SNMP(netif, snmp_ifType_ethernet_csmacd, 100000000);

	netif->state = mac_ethernetif;
	netif->name[0] = IFNAME0;
	netif->name[1] = IFNAME1;

	/* We directly use etharp_output() here to save a function call.
	* You can instead declare your own function an call etharp_output()
	* from it if you have to do some checks before sending (e.g. if link
	* is available...) */
	netif->output = etharp_output;
	netif->linkoutput = ethernetif_output;

#if CONFIG_CPU_CH32F20X == 1
	int uuid = sys_uuid();
	netif->hwaddr[0] =  0x84;
	netif->hwaddr[1] =  0xC2;
	netif->hwaddr[2] =  0xE4;
	netif->hwaddr[3] =  (uuid >>  0) & 0xFF;
	netif->hwaddr[4] =  (uuid >>  8) & 0xFF;
	netif->hwaddr[5] =  (uuid >> 16) & 0xFF;
#else
	netif->hwaddr[0] =  MAC_ADDR_BYTE0;
	netif->hwaddr[1] =  MAC_ADDR_BYTE1;
	netif->hwaddr[2] =  MAC_ADDR_BYTE2;
	netif->hwaddr[3] =  MAC_ADDR_BYTE3;
	netif->hwaddr[4] =  MAC_ADDR_BYTE4;
	netif->hwaddr[5] =  MAC_ADDR_BYTE5;
#endif
	netif->hwaddr_len = ETH_HWADDR_LEN;
	//mac_ethernetif->ethaddr = (struct eth_addr *)&(netif->hwaddr[0]);

	/* maximum transfer unit */
	netif->mtu = MAC_MTU;

	/* device capabilities */
	/* don't set NETIF_FLAG_ETHARP if this device is not an ethernet one */
	netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP;

	/* initialize the hardware */
	mac_low_level_init(netif);
	lock = 0;
	return ERR_OK;
}
