/**
 * @file boot_diag.h
 * @brief Default Boot read-only diagnostic identity and qualification result.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_DIAG_H
#define UFM_BOOT_DIAG_H
#include "uds.h"

/** @brief Initialize read-only Boot DIDs. There is no programming authorization or service. */
bool boot_diag_init(UdsType *server, const IsoTp_Params *link, bool image_valid);
#endif
