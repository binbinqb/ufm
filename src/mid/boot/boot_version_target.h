/**
 * @file boot_version_target.h
 * @brief Fixed linked version record and restricted APP read of installed Boot.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_VERSION_TARGET_H
#define UFM_BOOT_VERSION_TARGET_H

#include "boot_version.h"

extern const uint8_t ufm_version_record[BOOT_VERSION_RECORD_SIZE];

/** @brief Read only the fixed Boot version slot, once after healthy Flash startup.
 * @return Accepted local snapshot or NULL. Does not imply physical ECC fault immunity.
 */
const uint8_t *boot_version_read_installed(void);

#endif
