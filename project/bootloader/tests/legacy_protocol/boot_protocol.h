/**
 * @file boot_protocol.h
 * @brief Foreground-only bench update transaction; transport owns ISO-TP.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef BOOT_PROTOCOL_H
#define BOOT_PROTOCOL_H
#include "boot_image.h"

typedef enum {
    BOOT_IDLE = 0, BOOT_READY, BOOT_ERASE, BOOT_DOWNLOAD,
    BOOT_VERIFY, BOOT_DONE, BOOT_FAILED
} boot_state_t;

typedef struct {
    uint8_t bytes[8];
    uint8_t len; /**< Zero means no response this step. */
} boot_reply_t;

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

/** @brief Initialize once on reset with the latched EVB maintenance decision and cold-verified image fact. */
void boot_protocol_init(boot_protocol_t *boot, const boot_flash_t *flash,
                        bool maintenance, bool image_valid);
/** @brief Accept one complete physically addressed PDU; returns reply in caller storage. */
void boot_protocol_request(boot_protocol_t *boot, const uint8_t *pdu,
                           uint16_t length, boot_reply_t *reply);
/** @brief Advance one erase/verify step. Caller retains produced response until sent. */
void boot_protocol_poll(boot_protocol_t *boot, boot_reply_t *reply);
#endif
