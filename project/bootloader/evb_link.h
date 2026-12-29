/**
 * @file evb_link.h
 * @brief Physical-only CAN0 diagnostic link shared by the two EVB images.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_EVB_MAINT_LINK_H
#define UFM_EVB_MAINT_LINK_H

#include <stdbool.h>
#include <stdint.h>

#define EVB_RX_PDU_LIMIT (258U) /**< SID, sequence and up to 256 application bytes. */

/** @brief Check the non-clearing Flash load/error startup facts; no command is launched. */
bool evb_media_ready(void);
/** @brief Start 500 kbit/s CAN0, exact physical request filter, and ISO-TP. */
bool evb_link_start(void);
/** @brief Poll CAN/ISO-TP and return a complete request length; zero means none. */
uint16_t evb_link_receive(uint8_t out[EVB_RX_PDU_LIMIT]);
/** @brief Attempt to send one reply. True means transport submission, not physical ACK. */
bool evb_link_send(const uint8_t *data, uint8_t size);
/** @brief Poll transport timers and RX without consuming a pending request. */
void evb_link_poll(void);

#endif
