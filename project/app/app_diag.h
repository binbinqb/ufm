/**
 * @file app_diag.h
 * @brief APP read-only diagnostic identity and installed software version.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_APP_DIAG_H
#define UFM_APP_DIAG_H

#include "uds.h"

/**
 * @brief Initialize the APP read-only identity service.
 * @param[out] server Caller-owned UDS instance.
 * @param[in] link ISO-TP configuration.
 * @param[in] app_record Readable 48-byte own version record, or NULL.
 * @param[in] boot_record Checked 48-byte installed Boot snapshot, or NULL.
 * @return True if the diagnostic server initialized.
 * @note Missing or invalid records remain unavailable; unregistered SIDs return NRC 0x11.
 */
bool app_diag_init(UdsType *server, const IsoTp_Params *link,
                   const uint8_t *app_record, const uint8_t *boot_record);
#endif
