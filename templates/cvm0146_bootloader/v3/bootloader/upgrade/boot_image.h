/**
 * @file boot_image.h
 * @brief Checked medium interface and boot-time image qualification.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef BOOT_IMAGE_H
#define BOOT_IMAGE_H

#include <stdbool.h>
#include <stdint.h>
#include "boot_layout.h"

/** Callbacks are synchronous, checked and owned by the target until reset.
 * Failure is terminal for this transaction; never report merely queued work as success.
 */
typedef struct {
    void *ctx;
    bool (*read)(void *ctx, uint32_t addr, uint8_t *out, uint32_t len);
    /** @brief True only after physical blank confirmation of the whole sector. */
    bool (*erase_sector)(void *ctx, uint32_t addr);
    /** @brief Program one aligned 256-byte section, report completed status. */
    bool (*write_section)(void *ctx, uint32_t addr, const uint8_t *data);
    bool (*vectors_valid)(void *ctx, uint32_t sp, uint32_t entry, uint32_t len);
} boot_flash_t;

/** @brief Validate commit, vectors and full stored image. Set optional length only on success. */
bool boot_image_valid(const boot_flash_t *flash, uint32_t *length);

/* Shared between the cold-start check and the foreground download transaction. */
bool boot_image_length_ok(uint32_t length);
bool boot_image_vectors_ok(const boot_flash_t *flash, uint32_t length);
bool boot_image_crc_step(const boot_flash_t *flash, uint32_t length,
                         uint32_t *offset, uint32_t *crc);
/** @brief Program one section (FF-padded) and independently read back all bytes. */
bool boot_image_write_section(const boot_flash_t *flash, uint32_t addr,
                              const uint8_t *data, uint32_t size);
bool boot_image_commit(const boot_flash_t *flash, uint32_t length, uint32_t crc);
#endif
