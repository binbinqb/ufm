/**
 * @file boot_version.h
 * @brief Decode a fixed read-only software version record.
 * @details The embedded record describes a particular build, not installer
 *          authorization. Its CRC detects damaged bytes, not forgery.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_VERSION_H
#define UFM_BOOT_VERSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOOT_VERSION_RECORD_SIZE   48U /**< Fixed serialized record, bytes. */
#define BOOT_VERSION_FORMAT        1U /**< Record and version DID format. */
#define BOOT_VERSION_ROLE_BOOT  0xB0U /**< Boot image role. */
#define BOOT_VERSION_ROLE_APP   0xA0U /**< Application image role. */

#define BOOT_DID_SW_VERSION  0xF1B0U /**< Private EVB DID, not ISO-defined meaning. */
#define APP_DID_SW_VERSION   0xF1B1U /**< Private EVB DID. */
#define BOOT_DID_BUILD_ID    0xF1B2U /**< Four leading bytes of build inputs SHA-256. */
#define APP_DID_BUILD_ID     0xF1B3U /**< Four leading bytes of build inputs SHA-256. */

typedef struct {
    uint8_t software[4]; /**< Format, major, minor, patch. */
    uint8_t build_id[4]; /**< Short build locator, not authentication. */
} boot_version_info_t;

/**
 * @brief Validate a caller-supplied readable record snapshot.
 * @param[in] record Byte snapshot, or NULL if unavailable.
 * @param[in] bytes Exact snapshot size in bytes.
 * @param[in] expected_role Role of the image that owns the record.
 * @param[out] info Decoded data; unchanged on rejection.
 * @return True only for a structurally valid record with matching role and CRC.
 */
bool boot_version_decode(const uint8_t *record, size_t bytes, uint8_t expected_role,
                         boot_version_info_t *info);

#endif
