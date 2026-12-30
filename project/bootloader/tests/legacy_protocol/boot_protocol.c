/* U5 reference wire/transaction implementation; Host-only differential fixture. */
#ifndef UFM_U6_LEGACY_PROTOCOL_TEST
#error "U5 legacy protocol fixture is not a production source"
#endif
/**
 * @file boot_protocol.c
 * @brief Bench-only UDS subset; never accepts target-selected write addresses.
 * @details RX -> session -> invalidate metadata -> erase -> transfer -> verify -> commit.
 *          Only poll advances ERASE and VERIFY. TX ownership and timeouts stay in the adapter.
 * @author binbina <qingbinjia@qq.com>
 */
#include <stddef.h>
#include <string.h>
#include "boot_protocol.h"

static uint32_t load_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void reject(boot_reply_t *r, uint8_t sid, uint8_t nrc)
{
    r->bytes[0] = 0x7FU;
    r->bytes[1] = sid;
    r->bytes[2] = nrc;
    r->len = 3U;
}

static void fail(boot_protocol_t *b, boot_reply_t *r, uint8_t sid, uint8_t nrc)
{
    b->state = BOOT_FAILED;
    reject(r, sid, nrc);
}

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

static void read_did(const boot_protocol_t *b, const uint8_t *p, uint16_t n, boot_reply_t *r)
{
    if (n != 3U) {
        reject(r, 0x22U, 0x13U);
        return;
    }
    r->bytes[0] = 0x62U;
    r->bytes[1] = p[1];
    r->bytes[2] = p[2];
    if (p[1] == 0xF1U && p[2] == 0x89U) {
        r->bytes[3] = 0xB0U;
        r->bytes[4] = 1U;
        r->bytes[5] = 0U;
        r->bytes[6] = 0U;
        r->len = 7U;
    } else if (p[1] == 0xF1U && p[2] == 0xA0U) {
        r->bytes[3] = (uint8_t)b->maintenance;
        r->bytes[4] = (uint8_t)b->image_valid;
        r->bytes[5] = (uint8_t)b->state;
        r->len = 6U;
    } else {
        reject(r, 0x22U, 0x31U);
    }
}

static void start_download(boot_protocol_t *b, const uint8_t *p, uint16_t n, boot_reply_t *r)
{
    uint32_t length;
    if (b->state != BOOT_READY) {
        reject(r, 0x34U, 0x24U);
        return;
    }
    if (n != 11U) {
        reject(r, 0x34U, 0x13U);
        return;
    }
    length = load_be32(p + 7);
    if (p[1] != 0U || p[2] != 0x44U || load_be32(p + 3) != BOOT_APP_BASE ||
        !boot_image_length_ok(length)) {
        reject(r, 0x34U, 0x31U);
        return;
    }
    b->length = length;
    b->offset = 0U;
    b->next_sequence = 1U;
    b->meta_erased = false;
    b->state = BOOT_ERASE;
    reject(r, 0x34U, 0x78U);
}

static void transfer(boot_protocol_t *b, const uint8_t *p, uint16_t n, boot_reply_t *r)
{
    uint32_t size;
    uint32_t expected;
    if (b->state != BOOT_DOWNLOAD) {
        reject(r, 0x36U, 0x24U);
        return;
    }
    if (n <= 2U || n > BOOT_BLOCK_MAX + 2U) {
        fail(b, r, 0x36U, 0x13U);
        return;
    }
    size = (uint32_t)n - 2U;
    expected = b->length - b->offset;
    if (expected > BOOT_PROGRAM_SIZE) {
        expected = BOOT_PROGRAM_SIZE;
    }
    if (size != expected) {
        fail(b, r, 0x36U, 0x31U);
        return;
    }
    if (p[1] != b->next_sequence) {
        fail(b, r, 0x36U, 0x73U);
        return;
    }
    if (!boot_image_write_section(b->flash, BOOT_APP_BASE + b->offset, p + 2U, size)) {
        fail(b, r, 0x36U, 0x72U);
        return;
    }
    b->offset += size;
    ++b->next_sequence;
    r->bytes[0] = 0x76U;
    r->bytes[1] = p[1];
    r->len = 2U;
}

static void finish(boot_protocol_t *b, const uint8_t *p, uint16_t n, boot_reply_t *r)
{
    if (b->state != BOOT_DOWNLOAD) {
        reject(r, 0x37U, 0x24U);
        return;
    }
    if (n != 5U) {
        fail(b, r, 0x37U, 0x13U);
        return;
    }
    if (b->offset != b->length) {
        fail(b, r, 0x37U, 0x24U);
        return;
    }
    b->expected_crc = load_be32(p + 1);
    b->crc = UINT32_MAX;
    b->offset = 0U;
    b->state = BOOT_VERIFY;
    reject(r, 0x37U, 0x78U);
}

void boot_protocol_request(boot_protocol_t *b, const uint8_t *p, uint16_t n, boot_reply_t *r)
{
    static const uint8_t session_reply[] = {0x50U, 2U, 0U, 50U, 1U, 0xF4U};
    r->len = 0U;
    if (p == NULL || n == 0U) {
        return;
    }
    if (p[0] == 0x22U) {
        read_did(b, p, n, r);
        return;
    }
    if (b->state == BOOT_ERASE || b->state == BOOT_VERIFY) {
        reject(r, p[0], 0x21U);
        return;
    }
    if (!b->maintenance) {
        reject(r, p[0], 0x22U);
        return;
    }
    switch (p[0]) {
    case 0x10U:
        if (n != 2U) {
            reject(r, p[0], 0x13U);
        } else if (p[1] != 2U) {
            reject(r, p[0], 0x12U);
        } else {
            b->state = BOOT_READY;
            memcpy(r->bytes, session_reply, sizeof(session_reply));
            r->len = (uint8_t)sizeof(session_reply);
        }
        break;
    case 0x11U:
        if (n != 2U) {
            reject(r, 0x11U, 0x13U);
        } else if (p[1] != 1U) {
            reject(r, 0x11U, 0x12U);
        } else if (b->state != BOOT_DONE || !b->image_valid) {
            reject(r, 0x11U, 0x22U);
        } else {
            r->bytes[0] = 0x51U;
            r->bytes[1] = 1U;
            r->len = 2U;
        }
        break;
    case 0x34U:
        start_download(b, p, n, r);
        break;
    case 0x36U:
        transfer(b, p, n, r);
        break;
    case 0x37U:
        finish(b, p, n, r);
        break;
    default:
        reject(r, p[0], 0x11U);
        break;
    }
}

static void erase_step(boot_protocol_t *b, boot_reply_t *r)
{
    const boot_flash_t *f = b->flash;
    if (!b->meta_erased) {
        /* Any uncertain erase invalidates the cached qualification; cold start rechecks it. */
        b->image_valid = false;
        if (!f->erase_sector(f->ctx, BOOT_META_BASE)) {
            fail(b, r, 0x34U, 0x72U);
            return;
        }
        /* erase_sector has already confirmed physical blank state. Do not
         * use programmed-phrase reads as an additional erased-state test. */
        b->meta_erased = true;
        return;
    }
    if (!f->erase_sector(f->ctx, BOOT_APP_BASE + b->offset)) {
        fail(b, r, 0x34U, 0x72U);
        return;
    }
    b->offset += BOOT_SECTOR_SIZE;
    if (b->offset >= b->length) {
        b->offset = 0U;
        b->state = BOOT_DOWNLOAD;
        r->bytes[0] = 0x74U;
        r->bytes[1] = 0x20U;
        r->bytes[2] = 0x01U;
        r->bytes[3] = 0x02U;
        r->len = 4U;
    }
}

static void verify_step(boot_protocol_t *b, boot_reply_t *r)
{
    if (b->offset < b->length) {
        if (!boot_image_crc_step(b->flash, b->length, &b->offset, &b->crc)) {
            fail(b, r, 0x37U, 0x72U);
        }
        return;
    }
    if ((b->crc ^ UINT32_MAX) != b->expected_crc ||
        !boot_image_vectors_ok(b->flash, b->length)) {
        fail(b, r, 0x37U, 0x72U);
        return;
    }
    if (!boot_image_commit(b->flash, b->length, b->expected_crc)) {
        fail(b, r, 0x37U, 0x72U);
        return;
    }
    b->state = BOOT_DONE;
    b->image_valid = true;
    r->bytes[0] = 0x77U;
    r->len = 1U;
}

void boot_protocol_poll(boot_protocol_t *b, boot_reply_t *r)
{
    r->len = 0U;
    if (b->state == BOOT_ERASE) {
        erase_step(b, r);
    } else if (b->state == BOOT_VERIFY) {
        verify_step(b, r);
    }
}
