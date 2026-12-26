/**
 * @file    fee_v2_scan.c
 * @brief   Independently replay FEE V2 records and classify cold-mount roles.
 * @details Read-only, one caller map and bounded work buffers; no command permit.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
/*
 * fee_v2_scan_zone -> scan_zone -> header mirror / fixed-slot replay
 *                 -> read logical payload / validate REC2 and SET2
 * fee_v2_mount -> scan all three zones -> classify known identities
 *              -> compare child checkpoint vs parent latest by exact bytes
 *              -> replay current again to publish its one map
 * Any unknown evidence invalidates normal authority. No erase/format is issued.
 */
#include "fee_v2_format.h"
#include <string.h>

#define SCAN_CHUNK_BYTES (32U) /**< @brief Maximum payload read/compare chunk. */

typedef struct {
    const fee_v2_config_t *cfg;
    const fee_v2_io_t *io;
    fee_v2_ref_t *map;
    size_t map_count;
    uint32_t fingerprint;
} scan_context_t;

typedef enum {
    GAP_UNKNOWN,
    GAP_DIRTY,
    GAP_ERASED,
    GAP_USED_FF
} gap_state_t;

static void clear_map(fee_v2_ref_t *map, size_t count)
{
    if (map != NULL) {
        for (size_t i = 0; i < count; ++i) {
            map[i].data_offset = FEE_V2_ABSENT_OFFSET;
            map[i].slot_offset = FEE_V2_ABSENT_OFFSET;
        }
    }
}

static void clear_scan(fee_v2_scan_t *scan)
{
    memset(scan, 0, sizeof(*scan));
    scan->state = FEE_V2_ZONE_UNKNOWN;
    scan->header.identity.zone = FEE_V2_ABSENT_ZONE;
    scan->header.identity.parent = FEE_V2_ABSENT_ZONE;
    scan->header.identity.retire = FEE_V2_ABSENT_ZONE;
    scan->data_end = FEE_V2_HEADER_BYTES;
    scan->closed_tail = true;
}

static bool context_init(scan_context_t *ctx, const fee_v2_config_t *cfg,
    const fee_v2_io_t *io, fee_v2_ref_t *map, size_t count)
{
    clear_map(map, count);
    uint32_t fingerprint;
    if (io == NULL || io->read == NULL || io->probe == NULL || map == NULL ||
            !fee_v2_config_validate(cfg, &fingerprint) || count < cfg->key_count) {
        return false;
    }
    ctx->cfg = cfg;
    ctx->io = io;
    ctx->map = map;
    ctx->map_count = count;
    ctx->fingerprint = fingerprint;
    return true;
}

static bool valid_range(const scan_context_t *ctx, uint8_t zone, uint32_t offset, uint32_t length)
{
    return zone < FEE_V2_ZONE_COUNT && length != 0U &&
        offset < ctx->cfg->zone_bytes && length <= (uint32_t)ctx->cfg->zone_bytes - offset;
}

static bool read_bytes(const scan_context_t *ctx, uint8_t zone,
    uint32_t offset, uint8_t *dest, uint32_t length)
{
    if (!valid_range(ctx, zone, offset, length)) {
        return false;
    }
    return ctx->io->read(ctx->io->context, zone, (uint16_t)offset, dest, (uint16_t)length);
}

static fee_v2_probe_t probe_bytes(const scan_context_t *ctx, uint8_t zone,
    uint32_t offset, uint32_t length)
{
    if (!valid_range(ctx, zone, offset, length) ||
            offset % FEE_V2_PHRASE_BYTES != 0U ||
            length % FEE_V2_PHRASE_BYTES != 0U) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    fee_v2_probe_t status = ctx->io->probe(ctx->io->context, zone, (uint16_t)offset, (uint16_t)length);
    if (status != FEE_V2_PROBE_BLANK && status != FEE_V2_PROBE_OCCUPIED) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    return status;
}

static bool bytes_ff(const uint8_t *bytes, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (bytes[i] != 0xffU) {
            return false;
        }
    }
    return true;
}

/* Consume checked reads even if byte contents are not needed, to detect unreadable regions. */
static bool observe_range(const scan_context_t *ctx, uint8_t zone,
    uint32_t start, uint32_t end, bool *all_ff)
{
    if (end < start || end > ctx->cfg->zone_bytes) {
        return false;
    }
    uint8_t buf[SCAN_CHUNK_BYTES];
    bool blank = true;
    while (start < end) {
        uint32_t count = end - start;
        if (count > sizeof(buf)) {
            count = sizeof(buf);
        }
        if (!read_bytes(ctx, zone, start, buf, count)) {
            return false;
        }
        if (!bytes_ff(buf, count)) {
            blank = false;
        }
        start += count;
    }
    *all_ff = blank;
    return true;
}

/* Byte FF and physical blank are deliberately separate observations. */
static gap_state_t inspect_gap(const scan_context_t *ctx, uint8_t zone,
    uint32_t start, uint32_t end)
{
    bool all_ff;
    if (!observe_range(ctx, zone, start, end, &all_ff)) {
        return GAP_UNKNOWN;
    }
    if (start == end) {
        return GAP_ERASED;
    }
    fee_v2_probe_t probe = probe_bytes(ctx, zone, start, end - start);
    if (probe == FEE_V2_PROBE_UNKNOWN) {
        return GAP_UNKNOWN;
    }
    if (!all_ff) {
        if (probe == FEE_V2_PROBE_BLANK) {
            return GAP_UNKNOWN;
        }
        return GAP_DIRTY;
    }
    if (probe == FEE_V2_PROBE_BLANK) {
        return GAP_ERASED;
    }
    return GAP_USED_FF;
}

static uint32_t padded_length(uint16_t length)
{
    return ((uint32_t)length + 7U) & ~7U;
}

/**
 * @brief Check a committed record; optionally stream its bytes into the checkpoint digest.
 * @details Padding is checked separately from the logical record CRC.
 */
static bool check_payload(const scan_context_t *ctx, const fee_v2_identity_t *identity,
    uint16_t slot, uint16_t data, uint16_t length, const uint8_t index[FEE_V2_INDEX_BYTES],
    uint32_t *set_crc)
{
    uint8_t buf[SCAN_CHUNK_BYTES];
    uint32_t remaining = length;
    uint32_t cursor = data;
    uint32_t record_crc = fee_v2_record_crc_begin(ctx->cfg, ctx->fingerprint, identity, slot, index);
    while (remaining > 0U) {
        uint32_t count = remaining;
        if (count > sizeof(buf)) {
            count = sizeof(buf);
        }
        if (!read_bytes(ctx, identity->zone, cursor, buf, count)) {
            return false;
        }
        record_crc = fee_v2_crc_update(record_crc, buf, count);
        if (set_crc != NULL) {
            *set_crc = fee_v2_crc_update(*set_crc, buf, count);
        }
        remaining -= count;
        cursor += count;
    }
    bool padding_ff;
    if (!observe_range(ctx, identity->zone, cursor, (uint32_t)data + padded_length(length), &padding_ff) ||
            !padding_ff) {
        return false;
    }
    return fee_v2_record_crc_matches(index + FEE_V2_PHRASE_BYTES, record_crc);
}

/* A valid incomplete descriptor must bound the orphan precisely. Any plausible
 * later REC2 tag in that span is ambiguous, even when it is merely payload. */
static bool incomplete_tail(const scan_context_t *ctx, uint8_t zone, uint32_t slot,
    uint16_t data, uint16_t length)
{
    uint32_t end = (uint32_t)data + padded_length(length);
    bool ignored_ff;
    if (probe_bytes(ctx, zone, slot + FEE_V2_PHRASE_BYTES, FEE_V2_PHRASE_BYTES) != FEE_V2_PROBE_BLANK ||
            inspect_gap(ctx, zone, end, slot) != GAP_ERASED ||
            !observe_range(ctx, zone, data, end, &ignored_ff)) {
        return false;
    }
    for (uint32_t later = slot - FEE_V2_INDEX_BYTES; later >= data; later -= FEE_V2_INDEX_BYTES) {
        uint8_t tag[4];
        if (!read_bytes(ctx, zone, later + 12U, tag, sizeof(tag)) ||
                memcmp(tag, "REC2", sizeof(tag)) == 0) {
            return false;
        }
        if (later < (uint32_t)data + FEE_V2_INDEX_BYTES) {
            break;
        }
    }
    return true;
}

static bool check_checkpoint_key(const scan_context_t *ctx, uint16_t index,
    uint16_t *next_key, uint32_t *digest)
{
    if (index < *next_key) {
        return false;
    }
    while (*next_key < index) {
        *digest = fee_v2_set_crc_key(*digest, &ctx->cfg->keys[*next_key], false);
        ++*next_key;
    }
    *digest = fee_v2_set_crc_key(*digest, &ctx->cfg->keys[index], true);
    ++*next_key;
    return true;
}

/* Fixed descending index slots are independent of all on-media lengths. */
static bool replay(const scan_context_t *ctx, const fee_v2_header_t *header, fee_v2_scan_t *result)
{
    uint8_t zone = header->identity.zone;
    uint32_t data_end = FEE_V2_HEADER_BYTES;
    uint32_t slot = (uint32_t)ctx->cfg->zone_bytes - FEE_V2_HEADER_BYTES - FEE_V2_INDEX_BYTES;
    uint16_t records = 0U;
    uint16_t next_key = 0U;
    uint32_t digest = fee_v2_set_crc_begin(ctx->cfg, ctx->fingerprint);
    bool closed = false;

    while (slot >= data_end + FEE_V2_GAP_BYTES) {
        uint8_t index[FEE_V2_INDEX_BYTES];
        uint16_t key_index;
        uint16_t offset;
        if (!read_bytes(ctx, zone, slot, index, sizeof(index))) {
            return false;
        }
        if (bytes_ff(index + FEE_V2_PHRASE_BYTES, FEE_V2_PHRASE_BYTES)) {
            if (bytes_ff(index, FEE_V2_PHRASE_BYTES)) {
                gap_state_t gap = inspect_gap(ctx, zone, data_end, slot + FEE_V2_INDEX_BYTES);
                if (gap == GAP_UNKNOWN || gap == GAP_DIRTY) {
                    return false;
                }
                closed = gap == GAP_USED_FF;
                break;
            }
            if (!fee_v2_descriptor_decode(ctx->cfg, (uint16_t)slot, index, &key_index, &offset) ||
                    offset != data_end ||
                    !incomplete_tail(ctx, zone, slot, offset, ctx->cfg->keys[key_index].length)) {
                return false;
            }
            closed = true;
            break;
        }
        if (!fee_v2_descriptor_decode(ctx->cfg, (uint16_t)slot, index, &key_index, &offset) ||
                offset != data_end) {
            return false;
        }
        uint32_t *checkpoint_crc = NULL;
        if (records < header->checkpoint_count) {
            if (!check_checkpoint_key(ctx, key_index, &next_key, &digest)) {
                return false;
            }
            checkpoint_crc = &digest;
        }
        uint16_t length = ctx->cfg->keys[key_index].length;
        if (!check_payload(ctx, &header->identity, (uint16_t)slot, offset, length, index, checkpoint_crc)) {
            return false;
        }
        ctx->map[key_index].data_offset = offset;
        ctx->map[key_index].slot_offset = (uint16_t)slot;
        ++records;
        data_end += padded_length(length);
        slot -= FEE_V2_INDEX_BYTES;
    }
    if (slot < data_end + FEE_V2_GAP_BYTES) {
        gap_state_t gap = inspect_gap(ctx, zone, data_end, slot + FEE_V2_INDEX_BYTES);
        if (gap == GAP_UNKNOWN || gap == GAP_DIRTY) {
            return false;
        }
        closed = gap == GAP_USED_FF;
    }
    if (records < header->checkpoint_count) {
        return false;
    }
    while (next_key < ctx->cfg->key_count) {
        digest = fee_v2_set_crc_key(digest, &ctx->cfg->keys[next_key], false);
        ++next_key;
    }
    if (fee_v2_crc_finish(digest) != header->checkpoint_digest) {
        return false;
    }
    /* Generation 1 is the genesis/import checkpoint, never an active log. */
    if (header->identity.generation == 1U && (records != header->checkpoint_count || closed)) {
        return false;
    }
    result->entries = records;
    result->data_end = (uint16_t)data_end;
    result->closed_tail = closed;
    return true;
}

static void scan_zone(const scan_context_t *ctx, uint8_t zone, fee_v2_scan_t *result)
{
    clear_scan(result);
    clear_map(ctx->map, ctx->map_count);
    fee_v2_probe_t whole = probe_bytes(ctx, zone, 0U, ctx->cfg->zone_bytes);
    if (whole == FEE_V2_PROBE_UNKNOWN) {
        return;
    }
    if (whole == FEE_V2_PROBE_BLANK) {
        bool all_ff;
        if (observe_range(ctx, zone, 0U, ctx->cfg->zone_bytes, &all_ff) && all_ff) {
            result->state = FEE_V2_ZONE_BLANK;
        }
        return;
    }

    uint8_t front[FEE_V2_HEADER_BYTES];
    uint8_t tail[FEE_V2_HEADER_BYTES];
    uint32_t tail_offset = (uint32_t)ctx->cfg->zone_bytes - FEE_V2_HEADER_BYTES;
    fee_v2_header_t first;
    fee_v2_header_t last;
    if (!read_bytes(ctx, zone, 0U, front, sizeof(front)) ||
            !read_bytes(ctx, zone, tail_offset, tail, sizeof(tail))) {
        return;
    }
    fee_v2_header_state_t a = fee_v2_decode_header(ctx->cfg, zone, front, &first);
    fee_v2_header_state_t b = fee_v2_decode_header(ctx->cfg, zone, tail, &last);
    if (a == FEE_V2_HEADER_INVALID || b != a || memcmp(front, tail, 48U) != 0) {
        return;
    }

    result->header = first;
    if (a == FEE_V2_HEADER_PREPARED) {
        bool ignored_ff;
        if (probe_bytes(ctx, zone, 56U, 8U) == FEE_V2_PROBE_BLANK &&
                probe_bytes(ctx, zone, tail_offset + 56U, 8U) == FEE_V2_PROBE_BLANK &&
                observe_range(ctx, zone, FEE_V2_HEADER_BYTES, tail_offset, &ignored_ff)) {
            result->state = FEE_V2_ZONE_PREPARED;
        }
        return;
    }

    if (memcmp(front, tail, sizeof(front)) != 0 || !replay(ctx, &first, result)) {
        clear_map(ctx->map, ctx->map_count);
        return;
    }
    result->state = FEE_V2_ZONE_SEALED;
}

bool fee_v2_scan_zone(const fee_v2_config_t *cfg, const fee_v2_io_t *io, uint8_t zone,
    fee_v2_ref_t *map, size_t map_count, fee_v2_scan_t *result)
{
    scan_context_t ctx;
    if (result != NULL) {
        clear_scan(result);
    }
    if (!context_init(&ctx, cfg, io, map, map_count) || result == NULL ||
            zone >= FEE_V2_ZONE_COUNT) {
        return false;
    }
    scan_zone(&ctx, zone, result);
    return true;
}

static bool same_identity(const fee_v2_identity_t *a, const fee_v2_identity_t *b)
{
    return a->zone == b->zone && a->generation == b->generation &&
        a->parent == b->parent && a->parent_generation == b->parent_generation &&
        a->retire == b->retire && a->retire_generation == b->retire_generation;
}

static bool same_scan(const fee_v2_scan_t *a, const fee_v2_scan_t *b)
{
    return a->state == FEE_V2_ZONE_SEALED && b->state == FEE_V2_ZONE_SEALED &&
        same_identity(&a->header.identity, &b->header.identity) &&
        a->header.checkpoint_count == b->header.checkpoint_count &&
        a->header.checkpoint_digest == b->header.checkpoint_digest &&
        a->entries == b->entries && a->data_end == b->data_end &&
        a->closed_tail == b->closed_tail;
}

static bool linked(const fee_v2_identity_t *child, const fee_v2_identity_t *parent)
{
    return child->generation > 1U &&
        child->parent == parent->zone && child->parent_generation == parent->generation &&
        child->generation - 1U == parent->generation;
}

static bool payload_equal(const scan_context_t *ctx, uint8_t a, uint16_t a_offset,
    uint8_t b, uint16_t b_offset, uint16_t length)
{
    uint8_t first[SCAN_CHUNK_BYTES];
    uint8_t second[SCAN_CHUNK_BYTES];
    uint32_t shift = 0U;
    while (shift < length) {
        uint32_t count = length - shift;
        if (count > sizeof(first)) {
            count = sizeof(first);
        }
        if (!read_bytes(ctx, a, (uint32_t)a_offset + shift, first, count) ||
                !read_bytes(ctx, b, (uint32_t)b_offset + shift, second, count) ||
                memcmp(first, second, count) != 0) {
            return false;
        }
        shift += count;
    }
    return true;
}

/* Rebuild the parent's latest map, then stream the child's original checkpoint
 * in key order. Presence and actual payload bytes must match; CRC alone cannot vote. */
static bool checkpoint_equal(const scan_context_t *ctx, const fee_v2_scan_t *child,
    const fee_v2_scan_t *parent)
{
    const fee_v2_identity_t *c = &child->header.identity;
    const fee_v2_identity_t *p = &parent->header.identity;
    fee_v2_scan_t reference;
    scan_zone(ctx, p->zone, &reference);
    if (!same_scan(parent, &reference)) {
        return false;
    }

    uint16_t count = child->header.checkpoint_count;
    uint16_t slot = ctx->cfg->zone_bytes - FEE_V2_HEADER_BYTES - FEE_V2_INDEX_BYTES;
    uint16_t used = 0U;
    uint16_t child_key = 0U;
    uint16_t child_offset = 0U;
    bool loaded = false;
    for (uint16_t i = 0U; i < ctx->cfg->key_count; ++i) {
        if (!loaded && used < count) {
            uint8_t desc[FEE_V2_PHRASE_BYTES];
            if (!read_bytes(ctx, c->zone, slot, desc, sizeof(desc)) ||
                    !fee_v2_descriptor_decode(ctx->cfg, slot, desc, &child_key, &child_offset)) {
                return false;
            }
            loaded = true;
        }
        bool parent_present = ctx->map[i].data_offset != FEE_V2_ABSENT_OFFSET;
        bool child_present = loaded && child_key == i;
        if (parent_present != child_present) {
            return false;
        }
        if (child_present) {
            if (!payload_equal(ctx, p->zone, ctx->map[i].data_offset,
                    c->zone, child_offset, ctx->cfg->keys[i].length)) {
                return false;
            }
            ++used;
            slot -= FEE_V2_INDEX_BYTES;
            loaded = false;
        }
    }
    return used == count;
}

static void mount_init(fee_v2_mount_t *mount)
{
    memset(mount, 0, sizeof(*mount));
    mount->current = FEE_V2_ABSENT_ZONE;
    mount->previous = FEE_V2_ABSENT_ZONE;
    mount->historical = FEE_V2_ABSENT_ZONE;
    mount->retire = FEE_V2_ABSENT_ZONE;
    for (unsigned i = 0U; i < FEE_V2_ZONE_COUNT; ++i) {
        clear_scan(&mount->zones[i]);
    }
}

static void historical_only(fee_v2_mount_t *mount, uint8_t candidate)
{
    mount->state = FEE_V2_MOUNT_HISTORICAL_ONLY;
    mount->historical = candidate; /* Position for diagnostics, not a published map. */
}

static bool retire_link(const fee_v2_identity_t *current, const fee_v2_identity_t *previous, uint8_t oldest)
{
    if (current->generation == 2U) {
        return current->retire == FEE_V2_ABSENT_ZONE && current->retire_generation == 0U;
    }
    return current->retire == oldest && previous->parent == oldest &&
        current->retire_generation == previous->parent_generation;
}

/* Sort at most three successfully replayed generation IDs; reject duplicates. */
static bool sort_sealed(const fee_v2_mount_t *mount, uint8_t good[FEE_V2_ZONE_COUNT], unsigned *count)
{
    *count = 0U;
    for (uint8_t i = 0U; i < FEE_V2_ZONE_COUNT; ++i) {
        if (mount->zones[i].state != FEE_V2_ZONE_SEALED) {
            continue;
        }
        uint64_t generation = mount->zones[i].header.identity.generation;
        unsigned at = *count;
        while (at > 0U && mount->zones[good[at - 1U]].header.identity.generation > generation) {
            good[at] = good[at - 1U];
            --at;
        }
        if (at > 0U && mount->zones[good[at - 1U]].header.identity.generation == generation) {
            return false;
        }
        good[at] = i;
        ++*count;
    }
    return true;
}

static void classify_mount(const scan_context_t *ctx, fee_v2_mount_t *mount)
{
    uint8_t good[FEE_V2_ZONE_COUNT];
    unsigned count;
    if (!sort_sealed(mount, good, &count)) {
        mount->state = FEE_V2_MOUNT_UNKNOWN;
        return;
    }
    uint8_t newest = FEE_V2_ABSENT_ZONE;
    if (count != 0U) {
        newest = good[count - 1U];
    }
    unsigned blank_count = 0U;
    for (uint8_t i = 0U; i < FEE_V2_ZONE_COUNT; ++i) {
        if (mount->zones[i].state == FEE_V2_ZONE_UNKNOWN) {
            historical_only(mount, newest);
            return;
        }
        if (mount->zones[i].state == FEE_V2_ZONE_BLANK) {
            ++blank_count;
        }
    }
    if (count == 0U) {
        mount->state = FEE_V2_MOUNT_INCOMPLETE;
        if (blank_count == FEE_V2_ZONE_COUNT) {
            mount->state = FEE_V2_MOUNT_VIRGIN;
        }
        return;
    }
    if (count < 2U) {
        historical_only(mount, newest);
        return;
    }

    uint8_t parent_id = good[count - 2U];
    const fee_v2_scan_t *current = &mount->zones[newest];
    const fee_v2_scan_t *previous = &mount->zones[parent_id];
    const fee_v2_identity_t *c = &current->header.identity;
    const fee_v2_identity_t *p = &previous->header.identity;
    if (!linked(c, p) || !checkpoint_equal(ctx, current, previous)) {
        historical_only(mount, newest);
        return;
    }
    /* The remaining ID is unique since the configuration has exactly three zones. */
    uint8_t third = (uint8_t)(0U + 1U + 2U - newest - parent_id);
    const fee_v2_scan_t *peer = &mount->zones[third];
    if (!retire_link(c, p, third)) {
        historical_only(mount, newest);
        return;
    }

    fee_v2_mount_state_t state;
    uint8_t retire = FEE_V2_ABSENT_ZONE;
    if (count == FEE_V2_ZONE_COUNT) {
        if (!linked(p, &peer->header.identity) ||
                c->retire != third || c->retire_generation != peer->header.identity.generation ||
                current->entries != current->header.checkpoint_count || current->closed_tail ||
                !checkpoint_equal(ctx, previous, peer)) {
            historical_only(mount, newest);
            return;
        }
        state = FEE_V2_MOUNT_RETIRE_PENDING;
        retire = third; /* Evidence only; no destructive permit exists. */
    } else if (peer->state == FEE_V2_ZONE_PREPARED) {
        const fee_v2_identity_t *candidate = &peer->header.identity;
        if (!linked(candidate, c) || candidate->retire != parent_id ||
                candidate->retire_generation != p->generation) {
            historical_only(mount, newest);
            return;
        }
        state = FEE_V2_MOUNT_PRECOMMIT_PENDING;
    } else {
        if (peer->state != FEE_V2_ZONE_BLANK) {
            historical_only(mount, newest);
            return;
        }
        state = FEE_V2_MOUNT_CURRENT;
    }

    /* The comparison reused the sole map. Publish only after replaying the
     * current zone again from the same stable medium and matching its evidence. */
    fee_v2_scan_t fresh;
    scan_zone(ctx, newest, &fresh);
    if (!same_scan(current, &fresh)) {
        historical_only(mount, newest);
        return;
    }
    mount->state = state;
    mount->current = newest;
    mount->previous = parent_id;
    mount->retire = retire;
}

bool fee_v2_mount(const fee_v2_config_t *cfg, const fee_v2_io_t *io,
    fee_v2_ref_t *map, size_t map_count, fee_v2_mount_t *result)
{
    scan_context_t ctx;
    if (result != NULL) {
        mount_init(result);
    }
    if (!context_init(&ctx, cfg, io, map, map_count) || result == NULL) {
        return false;
    }
    for (uint8_t i = 0U; i < FEE_V2_ZONE_COUNT; ++i) {
        scan_zone(&ctx, i, &result->zones[i]);
    }
    classify_mount(&ctx, result);
    if (result->current == FEE_V2_ABSENT_ZONE) {
        clear_map(map, map_count);
    }
    return true;
}
