/**
 * @file evb_diag.h
 * @brief One common read-only app/boot diagnostic binding; no additional service parser.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_EVB_DIAG_H
#define UFM_EVB_DIAG_H

#include "uds.h"
#include "boot_version.h"

/** @brief Register the single-DID read service using the supplied immutable identity policy.
 * @param[out] server Caller-owned UDS instance.
 * @param[in] link ISO-TP configuration for this instance.
 * @param[in] dids Static role-specific DID table.
 * @param[in] count DID count.
 * @param[in] unknown_nrc Role's response to any unregistered service.
 * @param[in] pending Eight-byte caller-owned reply retention buffer.
 * @param[in,out] job Optional caller-owned job storage; NULL for read-only binding.
 * @param[in] job_config Optional matching job hooks, valid for the server lifetime.
 * @return True on successful initialization.
 */
bool evb_diag_init(UdsType *server, const IsoTp_Params *link,
                   Uds_DidTable dids, uint16_t count, uint8_t unknown_nrc,
                   uint8_t pending[8], Uds_JobType *job,
                   const Uds_JobConfig *job_config);

/**
 * @brief Append two private, read-only DIDs for one validated role.
 * @param[in,out] dids Role table with caller-owned lifetime.
 * @param[in] count Current table entry count.
 * @param[in] capacity Total table capacity.
 * @param[in] record Readable fixed-size snapshot, or NULL.
 * @param[in] expected_role Role whose private DIDs are requested.
 * @param[out] info Static storage for decoded DID values.
 * @return Updated count; unchanged if the record is unavailable or invalid.
 */
uint16_t evb_diag_add_version(Uds_DidType *dids, uint16_t count, uint16_t capacity,
                              const uint8_t *record, uint8_t expected_role,
                              boot_version_info_t *info);

#endif
