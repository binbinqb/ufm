/**
 * @file app_diag.h
 * @brief APP read-only diagnostic identity.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_APP_DIAG_H
#define UFM_APP_DIAG_H

#include "uds.h"

/** @brief Initialize the APP identity service; unregistered SIDs return NRC 0x11. */
bool app_diag_init(UdsType *server, const IsoTp_Params *link);
#endif
