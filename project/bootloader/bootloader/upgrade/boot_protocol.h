/**
 * @file boot_protocol.h
 * @brief Single-slot image transaction owner; no UDS PDU parsing or transport.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef BOOT_PROTOCOL_H
#define BOOT_PROTOCOL_H

#include "boot_image.h"

typedef enum {
    BOOT_IDLE = 0, BOOT_READY, BOOT_ERASE, BOOT_DOWNLOAD,
    BOOT_VERIFY, BOOT_DONE, BOOT_FAILED
} boot_state_t;

typedef enum {
    BOOT_WORK_PENDING, BOOT_WORK_DONE, BOOT_WORK_FAILED
} boot_work_t;

typedef struct {
    const boot_flash_t *flash;
    uint32_t length;
    uint32_t offset;
    uint32_t crc;
    uint32_t expected_crc;
    boot_state_t state;
    uint8_t next_sequence;
    bool maintenance;
    bool image_valid;
    bool meta_erased;
} boot_protocol_t;

/** @brief Initialize once from startup maintenance permission and cold image fact. */
void boot_protocol_init(boot_protocol_t *boot, const boot_flash_t *flash,
                        bool maintenance, bool image_valid);
/** @brief Enter READY; retain the original maintenance policy. */
void boot_protocol_enter(boot_protocol_t *boot);
/** @brief Validate and prepare erase; zero or NRC, no media operation. */
uint8_t boot_protocol_download(boot_protocol_t *boot, uint32_t address, uint32_t length);
/** @brief Write one retained section (only after confirmed pending reply); zero or NRC. */
uint8_t boot_protocol_transfer(boot_protocol_t *boot, uint8_t sequence,
                               const uint8_t *data, uint16_t size);
/** @brief Validate transfer completion and prepare CRC/commit; zero or NRC. */
uint8_t boot_protocol_finish(boot_protocol_t *boot, uint32_t expected_crc);
/** @brief Advance exactly one erase or verify step. */
boot_work_t boot_protocol_poll(boot_protocol_t *boot);
/** @brief Malformed transfer/exit invalidates the current transaction. */
void boot_protocol_fail(boot_protocol_t *boot);
/** @brief Revoke maintenance for this startup, retaining actual image validity. */
void boot_protocol_revoke(boot_protocol_t *boot);
/** @brief True only for a committed, valid image. */
bool boot_protocol_reset_allowed(const boot_protocol_t *boot);
#endif
