/**
 * @file build_version_record.c
 * @brief Target-specific version bytes generated before compiling this image.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_version.h"
#include "ufm_version_bytes.h"

/* Retained in the dedicated read-only version execution region, not DFlash. */
const uint8_t ufm_version_record[BOOT_VERSION_RECORD_SIZE]
    __attribute__((used, section(".ufm_version"), aligned(8))) = {
        UFM_VERSION_BYTES
    };
