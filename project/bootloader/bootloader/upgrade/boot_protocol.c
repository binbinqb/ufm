/**
 * @file boot_protocol.c
 * @brief Own single-slot update state and checked Flash transaction.
 * @details Typed requests -> validate -> erase -> program -> CRC -> commit.
 *          The caller owns UDS replies and must confirm 78 before work.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_protocol.h"
#include "uds.h"
#include <stddef.h>
#include <string.h>

/* boot_protocol_download -> initialize BOOT_ERASE; no I/O
 * boot_protocol_poll     -> erase_step / verify_step
 * boot_protocol_transfer -> exact section length and sequence -> write/readback
 * boot_protocol_finish   -> initialize BOOT_VERIFY; commit only after CRC
 * boot_protocol_revoke   -> close maintenance, never claim media rollback
 */

static bool flash_ready(const boot_flash_t *flash)
{
    if (flash == NULL || flash->read == NULL || flash->vectors_valid == NULL) {
        return false;
    }
    return flash->erase_sector != NULL && flash->write_section != NULL;
}

void boot_protocol_init(boot_protocol_t *b, const boot_flash_t *flash,
                        bool maintenance, bool image_valid)
{
    memset(b, 0, sizeof(*b));
    b->flash = flash;
    b->maintenance = maintenance && flash_ready(flash);
    b->image_valid = image_valid;
}

void boot_protocol_enter(boot_protocol_t *b)
{
    b->state = BOOT_READY;
}

void boot_protocol_fail(boot_protocol_t *b)
{
    b->state = BOOT_FAILED;
}

void boot_protocol_revoke(boot_protocol_t *b)
{
    b->maintenance = false;
    if (b->state != BOOT_DONE && b->state != BOOT_IDLE) {
        boot_protocol_fail(b);
    }
}

bool boot_protocol_reset_allowed(const boot_protocol_t *b)
{
    return b->state == BOOT_DONE && b->image_valid;
}

uint8_t boot_protocol_download(boot_protocol_t *b, uint32_t address, uint32_t length)
{
    if (b->state != BOOT_READY) {
        return NRC_REQUEST_SEQUENCE_ERROR;
    }
    if (address != BOOT_APP_BASE || !boot_image_length_ok(length)) {
        return NRC_REQUEST_OUT_OF_RANGE;
    }
    b->length = length;
    b->offset = 0U;
    b->next_sequence = 1U;
    b->meta_erased = false;
    b->state = BOOT_ERASE;
    return 0U;
}

uint8_t boot_protocol_transfer(boot_protocol_t *b, uint8_t sequence,
                               const uint8_t *data, uint16_t size)
{
    uint32_t expected;
    if (!b->maintenance) {
        return NRC_CONDITIONS_NOT_CORRECT;
    }
    if (b->state != BOOT_DOWNLOAD) {
        return NRC_REQUEST_SEQUENCE_ERROR;
    }
    if (size == 0U || size > BOOT_BLOCK_MAX || data == NULL) {
        boot_protocol_fail(b);
        return NRC_INVALID_MESSAGE_LENGTH_OR_FORMAT;
    }
    expected = b->length - b->offset;
    if (expected > BOOT_PROGRAM_SIZE) {
        expected = BOOT_PROGRAM_SIZE;
    }
    if (size != expected) {
        boot_protocol_fail(b);
        return NRC_REQUEST_OUT_OF_RANGE;
    }
    if (sequence != b->next_sequence) {
        boot_protocol_fail(b);
        return NRC_WRONG_BLOCK_SEQUENCE_COUNTER;
    }
    if (!boot_image_write_section(b->flash, BOOT_APP_BASE + b->offset, data, size)) {
        boot_protocol_fail(b);
        return NRC_GENERAL_PROGRAMMING_FAILURE;
    }
    b->offset += size;
    ++b->next_sequence;
    return 0U;
}

uint8_t boot_protocol_finish(boot_protocol_t *b, uint32_t expected_crc)
{
    if (b->state != BOOT_DOWNLOAD) {
        return NRC_REQUEST_SEQUENCE_ERROR;
    }
    if (b->offset != b->length) {
        boot_protocol_fail(b);
        return NRC_REQUEST_SEQUENCE_ERROR;
    }
    b->expected_crc = expected_crc;
    b->crc = UINT32_MAX;
    b->offset = 0U;
    b->state = BOOT_VERIFY;
    return 0U;
}

static boot_work_t erase_step(boot_protocol_t *b)
{
    const boot_flash_t *f = b->flash;
    if (!b->meta_erased) {
        /* Any uncertain erase invalidates cached qualification; cold start rechecks it. */
        b->image_valid = false;
        if (!f->erase_sector(f->ctx, BOOT_META_BASE)) {
            boot_protocol_fail(b);
            return BOOT_WORK_FAILED;
        }
        /* erase_sector already confirmed physical blank state. */
        b->meta_erased = true;
        return BOOT_WORK_PENDING;
    }
    if (!f->erase_sector(f->ctx, BOOT_APP_BASE + b->offset)) {
        boot_protocol_fail(b);
        return BOOT_WORK_FAILED;
    }
    b->offset += BOOT_SECTOR_SIZE;
    if (b->offset >= b->length) {
        b->offset = 0U;
        b->state = BOOT_DOWNLOAD;
        return BOOT_WORK_DONE;
    }
    return BOOT_WORK_PENDING;
}

static boot_work_t verify_step(boot_protocol_t *b)
{
    if (b->offset < b->length) {
        if (!boot_image_crc_step(b->flash, b->length, &b->offset, &b->crc)) {
            boot_protocol_fail(b);
            return BOOT_WORK_FAILED;
        }
        return BOOT_WORK_PENDING;
    }
    /* CRC 不符时不再读取向量。两项均通过后才能提交有效标识。 */
    if ((b->crc ^ UINT32_MAX) != b->expected_crc) {
        boot_protocol_fail(b);
        return BOOT_WORK_FAILED;
    }
    if (!boot_image_vectors_ok(b->flash, b->length)) {
        boot_protocol_fail(b);
        return BOOT_WORK_FAILED;
    }
    if (!boot_image_commit(b->flash, b->length, b->expected_crc)) {
        boot_protocol_fail(b);
        return BOOT_WORK_FAILED;
    }
    b->state = BOOT_DONE;
    b->image_valid = true;
    return BOOT_WORK_DONE;
}

boot_work_t boot_protocol_poll(boot_protocol_t *b)
{
    if (!b->maintenance) {
        return BOOT_WORK_FAILED;
    }
    if (b->state == BOOT_ERASE) {
        return erase_step(b);
    }
    if (b->state == BOOT_VERIFY) {
        return verify_step(b);
    }
    return BOOT_WORK_FAILED;
}
