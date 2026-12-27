/**
 * @file    fee_v2_format.c
 * @brief   Encode and validate the FEE V2 byte representation in RAM.
 * @details No media I/O. Shared streaming CRC uses software ISO-HDLC only.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
/*
 * fee_v2_config_validate -> geometry / capacity -> CFG2 CRC
 * fee_v2_encode_header / fee_v2_decode_header -> identity -> PRE2 / SEA2 CRC
 * fee_v2_encode_record / fee_v2_descriptor_decode -> bounds -> REC2 CRC
 * fee_v2_checkpoint_digest / scanner -> SET2 CRC in canonical key order
 */
#include "fee_v2_format.h"
#include <string.h>

#define CRC_POLYNOMIAL (0xedb88320UL) /**< @brief Reflected CRC-32/ISO-HDLC polynomial. */

static uint16_t load16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t load32(const uint8_t *p)
{
    uint32_t value = 0U;
    for (unsigned i = 0U; i < 4U; ++i) {
        value |= (uint32_t)p[i] << (8U * i);
    }
    return value;
}

static uint64_t load64(const uint8_t *p)
{
    uint64_t value = 0U;
    for (unsigned i = 0U; i < 8U; ++i) {
        value |= (uint64_t)p[i] << (8U * i);
    }
    return value;
}

static void store16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void store32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0U; i < 4U; ++i) {
        p[i] = (uint8_t)(value >> (8U * i));
    }
}

static void store64(uint8_t *p, uint64_t value)
{
    for (unsigned i = 0U; i < 8U; ++i) {
        p[i] = (uint8_t)(value >> (8U * i));
    }
}

static uint32_t aligned_length(uint16_t length)
{
    return ((uint32_t)length + 7U) & ~7U;
}

static bool ff_bytes(const uint8_t *p, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i) {
        if (p[i] != 0xffU) {
            return false;
        }
    }
    return true;
}

uint32_t fee_v2_crc_update(uint32_t state, const uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        state ^= data[i];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            bool low_bit = (state & 1U) != 0U;
            state >>= 1U;
            if (low_bit) {
                state ^= CRC_POLYNOMIAL;
            }
        }
    }
    return state;
}

uint32_t fee_v2_crc_finish(uint32_t state)
{
    return state ^ FEE_V2_CRC_INIT;
}

uint32_t fee_v2_crc32(const uint8_t *data, size_t length)
{
    return fee_v2_crc_finish(fee_v2_crc_update(FEE_V2_CRC_INIT, data, length));
}

static uint32_t tag_crc(const char tag[4], const uint8_t *data, size_t length)
{
    uint32_t state = fee_v2_crc_update(FEE_V2_CRC_INIT, (const uint8_t *)tag, 4U);
    return fee_v2_crc_finish(fee_v2_crc_update(state, data, length));
}

bool fee_v2_config_begin(const fee_v2_config_t *cfg, fee_v2_config_cursor_t *cursor)
{
    if (cfg == NULL || cursor == NULL || cfg->keys == NULL || cfg->key_count == 0U ||
            cfg->key_count > FEE_V2_MAX_KEYS) {
        return false;
    }
    uint32_t span = cfg->zone_bytes;
    if (span < FEE_V2_PAGE_BYTES || span % FEE_V2_PAGE_BYTES != 0U ||
            span > FEE_V2_WINDOW_BYTES / FEE_V2_ZONE_COUNT) {
        return false;
    }
    for (unsigned i = 0U; i < FEE_V2_ZONE_COUNT; ++i) {
        uint32_t start = cfg->zone_offsets[i];
        if (start % FEE_V2_PAGE_BYTES != 0U || start > FEE_V2_WINDOW_BYTES - span) {
            return false;
        }
        for (unsigned j = 0U; j < i; ++j) {
            uint32_t peer = cfg->zone_offsets[j];
            if (start < peer + span && peer < start + span) {
                return false;
            }
        }
    }

    /* Reject impossible key counts before touching the caller's key array. */
    const uint32_t budget = span - 2U * FEE_V2_HEADER_BYTES - FEE_V2_GAP_BYTES;
    const uint32_t minimum_record = FEE_V2_PHRASE_BYTES + FEE_V2_INDEX_BYTES;
    if ((uint32_t)cfg->key_count + 1U > budget / minimum_record) {
        return false;
    }

    uint8_t bytes[13];
    uint32_t state = fee_v2_crc_update(FEE_V2_CRC_INIT, (const uint8_t *)"CFG2", 4U);
    store32(bytes, cfg->layout_id);
    bytes[4] = FEE_V2_ZONE_COUNT;
    store32(bytes + 5, FEE_V2_PAGE_BYTES);
    store32(bytes + 9, FEE_V2_WINDOW_BYTES);
    state = fee_v2_crc_update(state, bytes, sizeof(bytes));
    for (unsigned i = 0U; i < FEE_V2_ZONE_COUNT; ++i) {
        bytes[0] = (uint8_t)i;
        store32(bytes + 1, cfg->zone_offsets[i]);
        store32(bytes + 5, span);
        state = fee_v2_crc_update(state, bytes, 9U);
    }
    store16(bytes, cfg->key_count);
    cursor->crc = fee_v2_crc_update(state, bytes, 2U);
    cursor->live = 0U;
    cursor->largest = 0U;
    cursor->budget = budget;
    cursor->index = 0U;
    return true;
}

fee_v2_config_step_t fee_v2_config_step(const fee_v2_config_t *cfg,
    fee_v2_config_cursor_t *cursor, uint32_t *fingerprint)
{
    const uint16_t i = cursor->index;
    if (i >= cfg->key_count) {
        return FEE_V2_CONFIG_INVALID;
    }
    const fee_v2_key_t *key = &cfg->keys[i];
    if (key->length == 0U || (i != 0U && key->key <= cfg->keys[i - 1U].key)) {
        return FEE_V2_CONFIG_INVALID;
    }
    uint32_t record = aligned_length(key->length) + FEE_V2_INDEX_BYTES;
    if (record > cursor->budget - cursor->live) {
        return FEE_V2_CONFIG_INVALID;
    }
    cursor->live += record;
    if (record > cursor->largest) {
        cursor->largest = record;
    }
    uint8_t bytes[4];
    store16(bytes, key->key);
    store16(bytes + 2, key->length);
    cursor->crc = fee_v2_crc_update(cursor->crc, bytes, sizeof(bytes));
    ++cursor->index;
    if (cursor->index != cfg->key_count) {
        return FEE_V2_CONFIG_BUSY;
    }
    if (cursor->largest > cursor->budget - cursor->live) {
        return FEE_V2_CONFIG_INVALID;
    }
    *fingerprint = fee_v2_crc_finish(cursor->crc);
    return FEE_V2_CONFIG_VALID;
}

bool fee_v2_config_validate(const fee_v2_config_t *cfg, uint32_t *fingerprint)
{
    fee_v2_config_cursor_t cursor;
    if (fingerprint == NULL || !fee_v2_config_begin(cfg, &cursor)) {
        return false;
    }
    fee_v2_config_step_t state;
    do {
        state = fee_v2_config_step(cfg, &cursor, fingerprint);
    } while (state == FEE_V2_CONFIG_BUSY);
    return state == FEE_V2_CONFIG_VALID;
}

uint32_t fee_v2_set_crc_begin(const fee_v2_config_t *cfg, uint32_t fingerprint)
{
    uint8_t bytes[10];
    store32(bytes, cfg->layout_id);
    store32(bytes + 4, fingerprint);
    store16(bytes + 8, cfg->key_count);
    uint32_t state = fee_v2_crc_update(FEE_V2_CRC_INIT, (const uint8_t *)"SET2", 4U);
    return fee_v2_crc_update(state, bytes, sizeof(bytes));
}

uint32_t fee_v2_set_crc_key(uint32_t state, const fee_v2_key_t *key, bool present)
{
    uint8_t bytes[5];
    store16(bytes, key->key);
    store16(bytes + 2, key->length);
    bytes[4] = 0U;
    if (present) {
        bytes[4] = 1U;
    }
    return fee_v2_crc_update(state, bytes, sizeof(bytes));
}

bool fee_v2_checkpoint_digest(const fee_v2_config_t *cfg, const uint8_t *const *values, uint32_t *digest)
{
    uint32_t fingerprint;
    if (values == NULL || digest == NULL || !fee_v2_config_validate(cfg, &fingerprint)) {
        return false;
    }
    uint32_t state = fee_v2_set_crc_begin(cfg, fingerprint);
    for (uint16_t i = 0U; i < cfg->key_count; ++i) {
        bool present = values[i] != NULL;
        state = fee_v2_set_crc_key(state, &cfg->keys[i], present);
        if (present) {
            state = fee_v2_crc_update(state, values[i], cfg->keys[i].length);
        }
    }
    *digest = fee_v2_crc_finish(state);
    return true;
}

static bool identity_valid(const fee_v2_identity_t *id)
{
    if (id->zone >= FEE_V2_ZONE_COUNT || id->generation == 0U) {
        return false;
    }
    if (id->generation == 1U) {
        return id->parent == FEE_V2_ABSENT_ZONE && id->parent_generation == 0U &&
            id->retire == FEE_V2_ABSENT_ZONE && id->retire_generation == 0U;
    }
    if (id->parent >= FEE_V2_ZONE_COUNT || id->parent == id->zone ||
            id->parent_generation != id->generation - 1U) {
        return false;
    }
    if (id->generation == 2U) {
        return id->retire == FEE_V2_ABSENT_ZONE && id->retire_generation == 0U;
    }
    return id->retire < FEE_V2_ZONE_COUNT && id->retire != id->zone &&
        id->retire != id->parent && id->retire_generation == id->generation - 2U;
}

bool fee_v2_encode_header(const fee_v2_config_t *cfg, const fee_v2_header_t *header, uint8_t out[FEE_V2_HEADER_BYTES])
{
    uint32_t fingerprint;
    if (header == NULL || out == NULL || !fee_v2_config_validate(cfg, &fingerprint)) {
        return false;
    }
    return fee_v2_encode_verified_header(cfg, fingerprint, header, out);
}

bool fee_v2_encode_verified_header(const fee_v2_config_t *cfg, uint32_t fingerprint,
    const fee_v2_header_t *header, uint8_t out[FEE_V2_HEADER_BYTES])
{
    if (cfg == NULL || header == NULL || out == NULL ||
            !identity_valid(&header->identity) || header->checkpoint_count > cfg->key_count) {
        return false;
    }
    const fee_v2_identity_t *id = &header->identity;
    memcpy(out, "FEE2", 4U);
    out[4] = 2U;
    out[5] = id->zone;
    out[6] = id->parent;
    out[7] = id->retire;
    store32(out + 8, cfg->layout_id);
    store32(out + 12, fingerprint);
    store64(out + 16, id->generation);
    store64(out + 24, id->parent_generation);
    store64(out + 32, id->retire_generation);
    store32(out + 40, tag_crc("PRE2", out, 40U));
    memcpy(out + 44, "PRE2", 4U);
    store16(out + 48, header->checkpoint_count);
    store16(out + 50, cfg->key_count);
    store32(out + 52, header->checkpoint_digest);
    store32(out + 56, tag_crc("SEA2", out, 56U));
    memcpy(out + 60, "SEA2", 4U);
    return true;
}

fee_v2_header_state_t fee_v2_decode_verified_header(const fee_v2_config_t *cfg, uint32_t fingerprint,
    uint8_t zone, const uint8_t bytes[FEE_V2_HEADER_BYTES], fee_v2_header_t *header)
{
    if (bytes == NULL || header == NULL || zone >= FEE_V2_ZONE_COUNT) {
        return FEE_V2_HEADER_INVALID;
    }
    if (memcmp(bytes, "FEE2", 4U) != 0 || bytes[4] != 2U || bytes[5] != zone ||
            load32(bytes + 8) != cfg->layout_id || load32(bytes + 12) != fingerprint ||
            memcmp(bytes + 44, "PRE2", 4U) != 0 ||
            load32(bytes + 40) != tag_crc("PRE2", bytes, 40U)) {
        return FEE_V2_HEADER_INVALID;
    }
    fee_v2_header_t decoded = {0};
    decoded.identity.zone = zone;
    decoded.identity.parent = bytes[6];
    decoded.identity.retire = bytes[7];
    decoded.identity.generation = load64(bytes + 16);
    decoded.identity.parent_generation = load64(bytes + 24);
    decoded.identity.retire_generation = load64(bytes + 32);
    if (!identity_valid(&decoded.identity)) {
        return FEE_V2_HEADER_INVALID;
    }
    if (ff_bytes(bytes + 56, 8U)) {
        *header = decoded;
        return FEE_V2_HEADER_PREPARED;
    }
    decoded.checkpoint_count = load16(bytes + 48);
    if (memcmp(bytes + 60, "SEA2", 4U) != 0 ||
            load32(bytes + 56) != tag_crc("SEA2", bytes, 56U) ||
            load16(bytes + 50) != cfg->key_count || decoded.checkpoint_count > cfg->key_count) {
        return FEE_V2_HEADER_INVALID;
    }
    decoded.checkpoint_digest = load32(bytes + 52);
    *header = decoded;
    return FEE_V2_HEADER_SEALED;
}

fee_v2_header_state_t fee_v2_decode_header(const fee_v2_config_t *cfg, uint8_t zone,
    const uint8_t bytes[FEE_V2_HEADER_BYTES], fee_v2_header_t *header)
{
    uint32_t fingerprint;
    if (bytes == NULL || header == NULL || zone >= FEE_V2_ZONE_COUNT ||
            !fee_v2_config_validate(cfg, &fingerprint)) {
        return FEE_V2_HEADER_INVALID;
    }
    return fee_v2_decode_verified_header(cfg, fingerprint, zone, bytes, header);
}

/* Sorted uint16 key count gives at most 16 binary-search comparisons. */
bool fee_v2_find_key(const fee_v2_config_t *cfg, uint16_t key, uint16_t *index)
{
    if (cfg == NULL || cfg->keys == NULL || index == NULL) {
        return false;
    }
    uint32_t low = 0U;
    uint32_t high = cfg->key_count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2U;
        uint16_t found = cfg->keys[mid].key;
        if (found == key) {
            *index = (uint16_t)mid;
            return true;
        }
        if (found < key) {
            low = mid + 1U;
        } else {
            high = mid;
        }
    }
    return false;
}

bool fee_v2_descriptor_decode(const fee_v2_config_t *cfg, uint16_t slot,
    const uint8_t descriptor[8], uint16_t *key_index, uint16_t *offset)
{
    uint16_t index;
    uint16_t length = load16(descriptor + 2);
    uint16_t data = load16(descriptor + 4);
    const uint32_t first_slot = (uint32_t)cfg->zone_bytes - FEE_V2_HEADER_BYTES - FEE_V2_INDEX_BYTES;
    if (slot > first_slot || (first_slot - slot) % FEE_V2_INDEX_BYTES != 0U ||
            data < FEE_V2_HEADER_BYTES || data % FEE_V2_PHRASE_BYTES != 0U ||
            length == 0U || load16(descriptor + 6) != 1U ||
            (uint32_t)data + aligned_length(length) + FEE_V2_GAP_BYTES > slot) {
        return false;
    }
    if (!fee_v2_find_key(cfg, load16(descriptor), &index) || cfg->keys[index].length != length) {
        return false;
    }
    *key_index = index;
    *offset = data;
    return true;
}

/* Encode one descriptor after configuration admission; validate the same slot
 * and key constraints that the cold parser uses. */
bool fee_v2_descriptor_encode(const fee_v2_config_t *cfg, uint16_t slot,
    uint16_t key, uint16_t offset, uint16_t length, uint8_t descriptor[8], uint16_t *key_index)
{
    uint8_t bytes[8];
    uint16_t decoded_offset;
    store16(bytes, key);
    store16(bytes + 2, length);
    store16(bytes + 4, offset);
    store16(bytes + 6, 1U);
    if (!fee_v2_descriptor_decode(cfg, slot, bytes, key_index, &decoded_offset)) {
        return false;
    }
    memcpy(descriptor, bytes, sizeof(bytes));
    return true;
}

uint32_t fee_v2_record_crc_begin(const fee_v2_config_t *cfg, uint32_t fingerprint,
    const fee_v2_identity_t *identity, uint16_t slot, const uint8_t descriptor[8])
{
    uint8_t bytes[19];
    store32(bytes, cfg->layout_id);
    store32(bytes + 4, fingerprint);
    bytes[8] = identity->zone;
    store64(bytes + 9, identity->generation);
    store16(bytes + 17, slot);
    uint32_t state = fee_v2_crc_update(FEE_V2_CRC_INIT, (const uint8_t *)"REC2", 4U);
    state = fee_v2_crc_update(state, bytes, sizeof(bytes));
    return fee_v2_crc_update(state, descriptor, 8U);
}

bool fee_v2_record_crc_matches(const uint8_t commit[8], uint32_t state)
{
    return memcmp(commit + 4, "REC2", 4U) == 0 && load32(commit) == fee_v2_crc_finish(state);
}

void fee_v2_record_commit_encode(uint32_t state, uint8_t commit[8])
{
    store32(commit, fee_v2_crc_finish(state));
    memcpy(commit + 4, "REC2", 4U);
}

bool fee_v2_encode_record(const fee_v2_config_t *cfg, const fee_v2_identity_t *identity,
    uint16_t slot, uint16_t key, uint16_t offset, const uint8_t *payload,
    uint16_t length, uint8_t out[FEE_V2_INDEX_BYTES])
{
    uint32_t fingerprint;
    uint16_t index;
    uint8_t descriptor[8];
    if (identity == NULL || out == NULL || payload == NULL ||
            !fee_v2_config_validate(cfg, &fingerprint) || !identity_valid(identity)) {
        return false;
    }
    if (!fee_v2_descriptor_encode(cfg, slot, key, offset, length, descriptor, &index)) {
        return false;
    }
    uint32_t state = fee_v2_record_crc_begin(cfg, fingerprint, identity, slot, descriptor);
    state = fee_v2_crc_update(state, payload, length);
    memcpy(out, descriptor, sizeof(descriptor));
    fee_v2_record_commit_encode(state, out + 8);
    return true;
}
