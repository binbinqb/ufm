/**
 * @file
 * Ethernet Interface Skeleton
 *
 */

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
#include "lwip/timeouts.h"
#include <lwip/stats.h>
#include <lwip/snmp.h>
#include "netif/etharp.h"

#include "ethernetif.h"
#include "ulp/sys.h"

//#define netifMTU							(1500)
#define netifINTERFACE_TASK_STACK_SIZE		( 350 )
#define netifINTERFACE_TASK_PRIORITY		( configMAX_PRIORITIES - 1 )
#define netifGUARD_BLOCK_TIME				( 250 )
/* The time to block waiting for input. */
#define emacBLOCK_TIME_WAITING_FOR_INPUT	( ( portTickType ) 100 )

/* Define those to better describe your network interface. */
#define IFNAME0 'e'
#define IFNAME1 'n'

static xSemaphoreHandle ethernetif_send_semaphore = NULL;
xSemaphoreHandle ethernetif_recv_semaphore = NULL;
xSemaphoreHandle ethernetif_link_semaphore = NULL;

static void arp_timer(void *arg);

/**
 * This function should be called when a packet is ready to be read
 * from the interface. It uses the function low_level_input() that
 * should handle the actual reception of bytes from the network
 * interface. Then the type of the received packet is determined and
 * the appropriate input function is called.
 *
 * @param netif the lwip network interface structure for this ethernetif
 */

void ethernetif_input_task( void * pvParameters )
{
	struct netif *netif = (struct netif *) pvParameters;
	struct pbuf *p;

	for( ;; ) {
		if(xSemaphoreTake(ethernetif_recv_semaphore, emacBLOCK_TIME_WAITING_FOR_INPUT) == pdTRUE) {
TRY_GET_NEXT_FRAME:
			p = low_level_input(netif);
			if(p != NULL) {
				if (ERR_OK != netif->input( p, netif)) {
					pbuf_free(p);
				}
				else {
					goto TRY_GET_NEXT_FRAME;
				}
			}
		}
	}
}

err_t ethernetif_output(struct netif *netif, struct pbuf *p)
{
	err_t ret = ERR_OK;
	if (xSemaphoreTake(ethernetif_send_semaphore, netifGUARD_BLOCK_TIME)) {
		ret = low_level_output(netif, p);
		xSemaphoreGive(ethernetif_send_semaphore);
	}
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
err_t ethernetif_init(struct netif *netif)
{
	LWIP_ASSERT("netif != NULL", (netif != NULL));
	vSemaphoreCreateBinary(ethernetif_send_semaphore);
	vSemaphoreCreateBinary(ethernetif_recv_semaphore);
	xSemaphoreTake( ethernetif_recv_semaphore, 0);
	vSemaphoreCreateBinary(ethernetif_link_semaphore);
	xSemaphoreTake( ethernetif_link_semaphore, 0);

	xTaskCreate(ethernetif_input_task, "eth_rx", netifINTERFACE_TASK_STACK_SIZE, netif,
		netifINTERFACE_TASK_PRIORITY, NULL
	);

	struct ethernetif *ethernetif = mem_malloc(sizeof(struct ethernetif));
	if (ethernetif == NULL) {
		LWIP_DEBUGF(NETIF_DEBUG, ("ethernetif_init: out of memory\n"));
		return ERR_MEM;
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

	netif->state = ethernetif;
	netif->name[0] = IFNAME0;
	netif->name[1] = IFNAME1;

	/* We directly use etharp_output() here to save a function call.
	* You can instead declare your own function an call etharp_output()
	* from it if you have to do some checks before sending (e.g. if link
	* is available...) */
	netif->output = etharp_output;
	netif->linkoutput = ethernetif_output;

	netif->hwaddr_len = ETHARP_HWADDR_LEN;
	netif->hwaddr[0] = MAC_ADDR_BYTE0;
	netif->hwaddr[1] = MAC_ADDR_BYTE1;
	netif->hwaddr[2] = MAC_ADDR_BYTE2;
#if CONFIG_CPU_STM32F4
	int uuid = *(int *) 0x1FFF7A10;
	netif->hwaddr[3] = (uuid >> 16) & 0xff;
	netif->hwaddr[4] = (uuid >>  8) & 0xff;
	netif->hwaddr[5] = (uuid >>  0) & 0xff;
#else
	netif->hwaddr[3] = MAC_ADDR_BYTE3;
	netif->hwaddr[4] = MAC_ADDR_BYTE4;
	netif->hwaddr[5] = MAC_ADDR_BYTE5;
#endif
	ethernetif->ethaddr = (struct eth_addr *)&(netif->hwaddr[0]);

	/* set netif maximum transfer unit */
	netif->mtu = 1500;

	/* Accept broadcast address and ARP traffic */
	netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP;

	/* initialize the hardware */
	low_level_init(netif);
	etharp_init();
	sys_timeout(ARP_TMR_INTERVAL, arp_timer, NULL);
	return ERR_OK;
}

static void arp_timer(void *arg)
{
	etharp_tmr();
	sys_timeout(ARP_TMR_INTERVAL, arp_timer, NULL);
}
