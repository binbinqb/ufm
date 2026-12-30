/**
 * @file boot_image.c
 * @brief Single-slot metadata and readback verification; CRC is not authentication.
 * @details At cold start: commit tag -> checked length -> vectors -> entire payload.
 *          At finalization: caller verifies payload -> one section containing descriptor and tag.
 * @author binbina <qingbinjia@qq.com>
 */
#include <stddef.h>
#include <string.h>
#include "boot_image.h"

#define CRC_POLY UINT32_C(0xEDB88320) /**< Reflected CRC-32/ISO-HDLC polynomial. */
#define VERIFY_CHUNK 256U            /**< Maximum payload bytes examined per step. */

static const uint8_t commit_tag[BOOT_PHRASE_SIZE] = {
    0x55U, 0x46U, 0x4DU, 0x31U, 0xAAU, 0xB9U, 0xB2U, 0xCEU
};

static uint32_t load_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void store_le32(uint8_t *p, uint32_t value)
{
    uint8_t i;
    for (i = 0U; i < 4U; ++i) {
        p[i] = (uint8_t)(value >> (8U * i));
    }
}

bool boot_image_length_ok(uint32_t length)
{
    if (length <= 8U || length > (BOOT_APP_LIMIT - BOOT_APP_BASE)) {
        return false;
    }
    return (length % BOOT_PHRASE_SIZE) == 0U;
}

bool boot_image_vectors_ok(const boot_flash_t *flash, uint32_t length)
{
    uint8_t bytes[8];
    uint32_t sp;
    uint32_t entry;
    uint32_t code;
    if (!boot_image_length_ok(length)) {
        return false;
    }
    if (!flash->read(flash->ctx, BOOT_APP_BASE, bytes, sizeof(bytes))) {
        return false;
    }
    sp = load_le32(bytes);
    entry = load_le32(bytes + 4);
    code = entry & ~UINT32_C(1);
    if ((entry & 1U) == 0U || (sp & 7U) != 0U) {
        return false;
    }
    if (code < BOOT_APP_BASE + 8U || code >= BOOT_APP_BASE + length) {
        return false;
    }
    return flash->vectors_valid(flash->ctx, sp, entry, length);
}

bool boot_image_crc_step(const boot_flash_t *flash, uint32_t length,
                         uint32_t *offset, uint32_t *crc)
{
    uint8_t bytes[VERIFY_CHUNK];
    uint32_t count;
    uint32_t i;
    uint8_t bit;
    if (!boot_image_length_ok(length) || *offset >= length) {
        return false;
    }
    count = length - *offset;
    if (count > sizeof(bytes)) {
        count = sizeof(bytes);
    }
    if (!flash->read(flash->ctx, BOOT_APP_BASE + *offset, bytes, count)) {
        return false;
    }
    for (i = 0U; i < count; ++i) {
        *crc ^= bytes[i];
        for (bit = 0U; bit < 8U; ++bit) {
            if ((*crc & 1U) != 0U) {
                *crc = (*crc >> 1) ^ CRC_POLY;
            } else {
                *crc >>= 1;
            }
        }
    }
    *offset += count;
    return true;
}

bool boot_image_write_section(const boot_flash_t *flash, uint32_t addr,
                              const uint8_t *data, uint32_t size)
{
    uint8_t section[BOOT_PROGRAM_SIZE];
    uint32_t i;
    if (flash == NULL || flash->write_section == NULL || flash->read == NULL) {
        return false;
    }
    if (data == NULL || size == 0U || size > sizeof(section) ||
        (addr % BOOT_PROGRAM_SIZE) != 0U) {
        return false;
    }
    /* Source bytes remain separate. Reuse the staging buffer for the independent
     * readback, including the physical tail outside the logical payload. */
    memset(section, 0xFF, sizeof(section));
    memcpy(section, data, size);
    if (!flash->write_section(flash->ctx, addr, section)) {
        return false;
    }
    if (!flash->read(flash->ctx, addr, section, sizeof(section))) {
        return false;
    }
    if (memcmp(section, data, size) != 0) {
        return false;
    }
    for (i = size; i < sizeof(section); ++i) {
        if (section[i] != 0xFFU) {
            return false;
        }
    }
    return true;
}

bool boot_image_commit(const boot_flash_t *flash, uint32_t length, uint32_t crc)
{
    uint8_t marker[16];
    store_le32(marker, length);
    store_le32(marker + 4U, crc);
    memcpy(marker + BOOT_PHRASE_SIZE, commit_tag, sizeof(commit_tag));
    /* The first 16 bytes retain the on-media format. One legal PFlash section
     * is written only after the complete image is verified. Not atomic on power loss. */
    return boot_image_write_section(flash, BOOT_META_BASE, marker, sizeof(marker));
}

bool boot_image_valid(const boot_flash_t *flash, uint32_t *length)
{
    uint8_t meta[16];
    uint32_t stored_len;
    uint32_t offset = 0U;
    uint32_t crc = UINT32_MAX;
    if (flash == NULL || flash->read == NULL || flash->vectors_valid == NULL) {
        return false;
    }
    if (!flash->read(flash->ctx, BOOT_META_BASE, meta, sizeof(meta))) {
        return false;
    }
    if (memcmp(meta + 8, commit_tag, sizeof(commit_tag)) != 0) {
        return false;
    }
    stored_len = load_le32(meta);
    if (!boot_image_vectors_ok(flash, stored_len)) {
        return false;
    }
    while (offset < stored_len) {
        if (!boot_image_crc_step(flash, stored_len, &offset, &crc)) {
            return false;
        }
    }
    if ((crc ^ UINT32_MAX) != load_le32(meta + 4)) {
        return false;
    }
    if (length != NULL) {
        *length = stored_len;
    }
    return true;
}
