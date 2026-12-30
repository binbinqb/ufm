/**
 * @file boot_version.c
 * @brief Read-only wire-independent UFVR record decoder.
 * @details No Flash access occurs here. The reader supplies a bounded snapshot.
 *          Validate size -> format and role -> digest presence -> CRC -> publish.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_version.h"
#include <string.h>

#define VERSION_DIGEST_OFFSET  12U /**< Full SHA-256 (32 bytes). */
#define VERSION_DIGEST_BYTES   32U /**< Full SHA-256 length. */
#define VERSION_CRC_OFFSET     44U /**< CRC-32 over preceding bytes. */
#define CRC_POLY UINT32_C(0xEDB88320) /**< CRC-32/ISO-HDLC, reflected. */

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t record_crc(const uint8_t *record)
{
    uint32_t crc = UINT32_MAX;
    unsigned i;
    for (i = 0U; i < VERSION_CRC_OFFSET; ++i) {
        crc ^= record[i];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            if ((crc & 1U) != 0U) {
                crc = (crc >> 1) ^ CRC_POLY;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc ^ UINT32_MAX;
}

static bool digest_present(const uint8_t *digest)
{
    bool all_zero = true;
    bool all_ff = true;
    for (unsigned i = 0U; i < VERSION_DIGEST_BYTES; ++i) {
        if (digest[i] != 0U) {
            all_zero = false;
        }
        if (digest[i] != 0xFFU) {
            all_ff = false;
        }
    }
    return !all_zero && !all_ff;
}

bool boot_version_decode(const uint8_t *record, size_t bytes, uint8_t expected_role,
                         boot_version_info_t *info)
{
    static const uint8_t magic[] = {'U', 'F', 'V', 'R'};
    if (record == NULL || info == NULL || bytes != BOOT_VERSION_RECORD_SIZE) {
        return false;
    }
    if (expected_role != BOOT_VERSION_ROLE_BOOT && expected_role != BOOT_VERSION_ROLE_APP) {
        return false;
    }
    if (memcmp(record, magic, sizeof(magic)) != 0 ||
        record[4] != BOOT_VERSION_FORMAT || record[5] != BOOT_VERSION_RECORD_SIZE) {
        return false;
    }
    if (record[6] != expected_role || record[7] != 0U || record[11] != 0U) {
        return false;
    }
    if (!digest_present(record + VERSION_DIGEST_OFFSET)) {
        return false;
    }
    if (record_crc(record) != read_le32(record + VERSION_CRC_OFFSET)) {
        return false;
    }

    info->software[0] = BOOT_VERSION_FORMAT;
    memcpy(info->software + 1U, record + 8U, 3U);
    memcpy(info->build_id, record + VERSION_DIGEST_OFFSET, sizeof(info->build_id));
    return true;
}
