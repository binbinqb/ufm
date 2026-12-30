/**
 * @file boot_diag.h
 * @brief Bind common UDS to the single Boot image transaction.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_DIAG_H
#define UFM_BOOT_DIAG_H

#include "boot_protocol.h"
#include "uds.h"

/** @brief Register exactly the six supported physical services and one job. */
bool boot_diag_init(UdsType *server, const IsoTp_Params *link,
                    boot_protocol_t *transaction, void (*reset)(void));
/** @brief Answer the qualified APP's pending 10 02 after reset, before CAN ingress. */
void boot_diag_app_handoff(UdsType *server);
/** @brief Revoke programming admission before aborting old transport state. */
void boot_diag_revoke(UdsType *server);
#endif
