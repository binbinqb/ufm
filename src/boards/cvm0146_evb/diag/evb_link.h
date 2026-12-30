/**
 * @file evb_link.h
 * @brief Physical-only CAN0 ingress and ISO-TP configuration for the two EVB images.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_EVB_MAINT_LINK_H
#define UFM_EVB_MAINT_LINK_H

#include <stdbool.h>
#include <stdint.h>
#include "isotp.h"

#define EVB_RX_PDU_LIMIT (258U) /**< SID, sequence and up to 256 application bytes. */

/** @brief Check non-clearing Flash load/error startup facts without launching a command. */
bool evb_media_ready(void);
/** @brief Start CAN0 and populate the caller-owned transport parameters; does not initialize a link. */
bool evb_link_open(IsoTp_Params *params);
/** @brief Observe read-only CAN link continuity; discard old RX on observed Bus-Off or outage. */
bool evb_link_readonly_ready(void);
/** @brief Deliver received physical data frames to the sole caller-owned ISO-TP instance. */
void evb_link_poll_rx(IsoTpType *link);
/** @brief Discard pending hardware RX without feeding ISO-TP during a job. */
bool evb_link_discard_rx(void);

/** @brief 等待本次 TX0 完成。超时或链路中断不允许复位。 */
bool evb_link_confirm_tx(void);
#endif
