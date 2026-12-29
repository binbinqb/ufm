/**
 * @file boot_diag.h
 * @brief Default Boot read-only identity, qualification and software version.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_DIAG_H
#define UFM_BOOT_DIAG_H
#include "uds.h"

/**
 * @brief Initialize read-only Boot DIDs; there is no programming service.
 * @param[out] server Caller-owned UDS instance.
 * @param[in] link ISO-TP configuration.
 * @param[in] image_valid Full APP image qualification result.
 * @param[in] boot_record Readable 48-byte own version record, or NULL.
 * @param[in] qualified_app_record Checked 48-byte APP snapshot, or NULL; ignored unless qualified.
 * @return True if the diagnostic server initialized.
 */
bool boot_diag_init(UdsType *server, const IsoTp_Params *link, bool image_valid,
                    const uint8_t *boot_record, const uint8_t *qualified_app_record);
#endif
