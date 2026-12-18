/**
* this file is used to provide net stack i/f func
*
* miaofng@2022-06-30 initial version
*
*/

#ifndef __ULP_MAC_H_
#define __ULP_MAC_H_

#include "ulp/config.h"
#include "lwip/err.h"
#include "lwip/netif.h"
#include "netif/ethernet.h"

#define MAC_MTU CONFIG_LWIP_MAC_MTU //1520

#if CONFIG_WITH_RTOS == 1
#include "ulp/os.h"
extern sys_sem_t mac_sem_recv;
extern sys_sem_t mac_sem_link;
#endif

/**
 * Helper struct to hold private data used to operate your ethernet interface.
 * Keeping the ethernet address of the MAC in this struct is not necessary
 * as it is already kept in the struct netif.
 * But this is only an example, anyway...
 */
typedef struct mac_ethernetif {
	//struct eth_addr *ethaddr;
} mac_ethernetif_t;

/**
 * In this function, the hardware should be initialized.
 * Called from ethernetif_init().
 *
 * @param netif the already initialized lwip network interface structure
 *        for this ethernetif
 */
void mac_low_level_init(struct netif *netif);

/**
 * This function should do the actual transmission of the packet. The packet is
 * contained in the pbuf that is passed to the function. This pbuf
 * might be chained.
 *
 * @param netif the lwip network interface structure for this ethernetif
 * @param p the MAC packet to send (e.g. IP packet including MAC addresses and type)
 * @return ERR_OK if the packet could be sent
 *         an err_t value if the packet couldn't be sent
 *
 * @note Returning ERR_MEM here if a DMA queue of your MAC is full can lead to
 *       strange results. You might consider waiting for space in the DMA queue
 *       to become availale since the stack doesn't retry to send a packet
 *       dropped because of memory failure (except for the TCP timers).
 */
err_t mac_low_level_output(struct netif *netif, struct pbuf *p);

/**
 * Should allocate a pbuf and transfer the bytes of the incoming
 * packet from the interface into the pbuf.
 *
 * @param netif the lwip network interface structure for this ethernetif
 * @return a pbuf filled with the received packet (including MAC header)
 *         NULL on memory error
 */
struct pbuf *mac_low_level_input(struct netif *netif);

#endif /*__ULP_MAC_H_*/
