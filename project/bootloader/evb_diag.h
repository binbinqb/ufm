/**
 * @file evb_diag.h
 * @brief One common read-only app/boot diagnostic binding; no additional service parser.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_EVB_DIAG_H
#define UFM_EVB_DIAG_H

#include "uds.h"

/** @brief Register the single-DID read service using the supplied immutable identity policy.
 * @param[out] server Caller-owned UDS instance.
 * @param[in] link ISO-TP configuration for this instance.
 * @param[in] dids Static role-specific DID table.
 * @param[in] count DID count.
 * @param[in] unknown_nrc Role's response to any unregistered service.
 * @param[in] pending Eight-byte caller-owned reply retention buffer.
 * @return True on successful initialization.
 */
bool evb_diag_init(UdsType *server, const IsoTp_Params *link,
                   Uds_DidTable dids, uint16_t count, uint8_t unknown_nrc,
                   uint8_t pending[8]);

#endif
