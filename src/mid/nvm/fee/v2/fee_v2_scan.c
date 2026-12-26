/**
 * @file    fee_v2_scan.c
 * @brief   Resume FEE V2 cold recovery one bounded work unit at a time.
 * @details Single caller map and stable owned medium; no write or erase permit.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
/*
 * fee_v2_mount_begin / fee_v2_scan_begin -> begin_job()
 * fee_v2_job_step() dispatches fee_v2_config_begin/step(), clear_next(),
 *   range_read_step/range_probe_step(), replay_next(), digest_key_step(),
 *   scan_route(), classify_mount(), compare_key_step(), compare_first/second().
 *   scan_start() resets one scan; end_job() publishes terminal evidence.
 * fee_v2_job_cancel -> finish_clear(); fee_v2_mount/scan_zone -> run_sync().
 *
 * Order: CONFIG -> CLEAR -> SCAN -> CLASSIFY -> COMPARE -> FINAL_SCAN -> DONE
 * A single-zone job stops after SCAN; failure/cancellation clears the map.
 */
#include "fee_v2_format.h"
#include <string.h>

typedef enum {
    ST_IDLE = 0, /* A zero-initialized job is idle, despite BUSY=0. */
    /* Configuration admission and physical zone headers. */
    ST_CONFIG_BEGIN, ST_CONFIG_KEY,
    ST_SCAN_CLEAR, ST_SCAN_PROBE_DONE, ST_SCAN_BLANK_DONE,
    ST_HEADER_FRONT, ST_HEADER_FRONT_CHECK, ST_HEADER_TAIL, ST_HEADER_TAIL_CHECK,
    ST_PREP_FRONT_SEAL, ST_PREP_TAIL_SEAL, ST_PREP_BODY_DONE,
    /* Reusable range cursors and fixed-slot replay. */
    ST_RANGE_READ, ST_RANGE_PROBE,
    ST_REPLAY_NEXT, ST_INDEX_CHECK, ST_DIGEST_KEY, ST_PAYLOAD_READ,
    ST_PADDING, ST_RECORD_COMMIT,
    ST_INCOMPLETE_COMMIT, ST_INCOMPLETE_GAP_DONE, ST_INCOMPLETE_BODY_DONE, ST_INCOMPLETE_TAG,
    ST_GAP_DONE, ST_DIGEST_END, ST_SCAN_ROUTE,
    /* Cross-zone role proof and terminal cleanup. */
    ST_CLASSIFY, ST_COMPARE_KEY, ST_COMPARE_FIRST, ST_COMPARE_SECOND,
    ST_FINISH_CLEAR
} job_stage_t;

typedef enum {
    RANGE_READ_ONLY,
    RANGE_PROBE_ONLY,
    RANGE_GAP
} range_mode_t;

typedef enum {
    GAP_UNKNOWN,
    GAP_DIRTY,
    GAP_ERASED,
    GAP_USED_FF
} gap_state_t;

typedef enum {
    SCAN_SINGLE,
    SCAN_INITIAL,
    SCAN_COMPARE_PARENT,
    SCAN_FINAL_CURRENT
} scan_purpose_t;

static void clear_ref(fee_v2_ref_t *ref)
{
    ref->data_offset = FEE_V2_ABSENT_OFFSET;
    ref->slot_offset = FEE_V2_ABSENT_OFFSET;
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

static bool active(const fee_v2_job_t *job)
{
    return job != NULL && job->stage != ST_IDLE && job->status == FEE_V2_STEP_BUSY;
}

static bool begin_job(fee_v2_job_t *job, const fee_v2_config_t *cfg,
    const fee_v2_io_t *io, fee_v2_ref_t *map, size_t count,
    uint8_t zone, fee_v2_mount_t *mount, fee_v2_scan_t *scan)
{
    /* A zero-initialized or terminal job is required. Busy reentry is inert. */
    if (active(job)) {
        return false;
    }
    if (mount != NULL) {
        mount_init(mount);
    }
    if (scan != NULL) {
        clear_scan(scan);
    }
    if (job == NULL) {
        return false;
    }
    memset(job, 0, sizeof(*job));
    job->status = FEE_V2_STEP_INVALID;
    if (cfg == NULL || io == NULL || io->read == NULL || io->probe == NULL ||
            map == NULL || count == 0U || count != cfg->key_count || count > FEE_V2_MAX_KEYS) {
        return false;
    }
    if (mount == NULL && (scan == NULL || zone >= FEE_V2_ZONE_COUNT)) {
        return false;
    }
    job->cfg = cfg;
    job->io = io;
    job->map = map;
    job->map_count = (uint16_t)count;
    job->mount_out = mount;
    job->scan_out = scan;
    job->zone = zone;
    mount_init(&job->working_mount);
    clear_scan(&job->scan);
    job->status = FEE_V2_STEP_BUSY;
    job->stage = ST_CONFIG_BEGIN;
    return true;
}

bool fee_v2_mount_begin(fee_v2_job_t *job, const fee_v2_config_t *cfg, const fee_v2_io_t *io,
    fee_v2_ref_t *map, size_t map_count, fee_v2_mount_t *result)
{
    return begin_job(job, cfg, io, map, map_count, 0U, result, NULL);
}

bool fee_v2_scan_begin(fee_v2_job_t *job, const fee_v2_config_t *cfg, const fee_v2_io_t *io,
    uint8_t zone, fee_v2_ref_t *map, size_t map_count, fee_v2_scan_t *result)
{
    return begin_job(job, cfg, io, map, map_count, zone, NULL, result);
}

static bool clear_next(fee_v2_job_t *job)
{
    if (job->clear_cursor < job->map_count) {
        clear_ref(&job->map[job->clear_cursor]);
        ++job->clear_cursor;
        return false;
    }
    return true;
}

static void end_job(fee_v2_job_t *job, fee_v2_step_t status)
{
    if (status == FEE_V2_STEP_DONE) {
        if (job->mount_out != NULL) {
            *job->mount_out = job->working_mount;
        } else {
            *job->scan_out = job->scan;
        }
    }
    job->status = status;
    job->stage = ST_IDLE;
}

static void finish_clear(fee_v2_job_t *job, fee_v2_step_t status)
{
    job->terminal = status;
    job->clear_cursor = 0U;
    job->stage = ST_FINISH_CLEAR;
}

bool fee_v2_job_cancel(fee_v2_job_t *job)
{
    if (!active(job)) {
        return false;
    }
    if (job->stage != ST_FINISH_CLEAR || job->terminal != FEE_V2_STEP_CANCELLED) {
        finish_clear(job, FEE_V2_STEP_CANCELLED);
    }
    return true;
}

static bool valid_range(const fee_v2_job_t *job, uint8_t zone, uint32_t offset, uint32_t length)
{
    return zone < FEE_V2_ZONE_COUNT && length != 0U && offset < job->cfg->zone_bytes &&
        length <= (uint32_t)job->cfg->zone_bytes - offset;
}

static bool read_bytes(const fee_v2_job_t *job, uint8_t zone,
    uint32_t offset, uint8_t *dest, uint32_t length)
{
    if (!valid_range(job, zone, offset, length) || length > FEE_V2_HEADER_BYTES ||
            length > FEE_V2_PAGE_BYTES - offset % FEE_V2_PAGE_BYTES) {
        return false;
    }
    return job->io->read(job->io->context, zone, (uint16_t)offset, dest, (uint16_t)length);
}

static fee_v2_probe_t probe_bytes(const fee_v2_job_t *job, uint8_t zone, uint32_t offset, uint32_t length)
{
    if (!valid_range(job, zone, offset, length) || offset % FEE_V2_PHRASE_BYTES != 0U ||
            length % FEE_V2_PHRASE_BYTES != 0U ||
            length > FEE_V2_PAGE_BYTES - offset % FEE_V2_PAGE_BYTES) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    fee_v2_probe_t status = job->io->probe(job->io->context, zone, (uint16_t)offset, (uint16_t)length);
    if (status != FEE_V2_PROBE_BLANK && status != FEE_V2_PROBE_OCCUPIED) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    return status;
}

/* Split both reads and probes at page boundaries, including either side of a comparison. */
static uint32_t page_chunk(uint32_t count, uint32_t offset)
{
    uint32_t page_left = FEE_V2_PAGE_BYTES - offset % FEE_V2_PAGE_BYTES;
    if (count > page_left) {
        count = page_left;
    }
    return count;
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

static uint32_t padded_length(uint16_t length)
{
    return ((uint32_t)length + 7U) & ~7U;
}

/* Raw FF and physical blank remain separate; known occupancy cannot hide a later error. */
static void range_done(fee_v2_job_t *job, gap_state_t result)
{
    job->range_result = (uint8_t)result;
    job->stage = job->range_next;
}

static void range_begin(fee_v2_job_t *job, uint32_t start, uint32_t end,
    range_mode_t mode, job_stage_t next)
{
    job->range_next = (uint8_t)next;
    if (end < start || end > job->cfg->zone_bytes) {
        range_done(job, GAP_UNKNOWN);
        return;
    }
    job->range_start = start;
    job->range_end = end;
    job->range_cursor = start;
    job->range_mode = (uint8_t)mode;
    job->range_all_ff = true;
    job->range_occupied = false;
    if (start == end) {
        range_done(job, GAP_ERASED);
        return;
    }
    if (mode == RANGE_PROBE_ONLY) {
        job->stage = ST_RANGE_PROBE;
    } else {
        job->stage = ST_RANGE_READ;
    }
}

static void range_read_step(fee_v2_job_t *job)
{
    uint32_t count = job->range_end - job->range_cursor;
    if (count > sizeof(job->scratch)) {
        count = sizeof(job->scratch);
    }
    count = page_chunk(count, job->range_cursor);
    if (!read_bytes(job, job->zone, job->range_cursor, job->scratch, count)) {
        range_done(job, GAP_UNKNOWN);
        return;
    }
    if (!bytes_ff(job->scratch, count)) {
        job->range_all_ff = false;
    }
    job->range_cursor += count;
    if (job->range_cursor != job->range_end) {
        return;
    }
    if (job->range_mode == RANGE_GAP) {
        job->range_cursor = job->range_start;
        job->stage = ST_RANGE_PROBE;
    } else if (job->range_all_ff) {
        range_done(job, GAP_ERASED);
    } else {
        range_done(job, GAP_DIRTY);
    }
}

static void range_probe_step(fee_v2_job_t *job)
{
    uint32_t count = job->range_end - job->range_cursor;
    uint32_t page_left = FEE_V2_PAGE_BYTES - job->range_cursor % FEE_V2_PAGE_BYTES;
    if (count > page_left) {
        count = page_left;
    }
    fee_v2_probe_t probe = probe_bytes(job, job->zone, job->range_cursor, count);
    if (probe == FEE_V2_PROBE_UNKNOWN) {
        range_done(job, GAP_UNKNOWN);
        return;
    }
    if (probe == FEE_V2_PROBE_OCCUPIED) {
        job->range_occupied = true;
    }
    job->range_cursor += count;
    if (job->range_cursor != job->range_end) {
        return;
    }
    if (!job->range_all_ff) {
        if (job->range_occupied) {
            range_done(job, GAP_DIRTY);
        } else {
            range_done(job, GAP_UNKNOWN);
        }
    } else if (job->range_occupied) {
        range_done(job, GAP_USED_FF);
    } else {
        range_done(job, GAP_ERASED);
    }
}

static void scan_start(fee_v2_job_t *job, uint8_t zone, scan_purpose_t purpose)
{
    job->zone = zone;
    job->scan_purpose = (uint8_t)purpose;
    clear_scan(&job->scan);
    job->clear_cursor = 0U;
    job->stage = ST_SCAN_CLEAR;
}

static void scan_finish(fee_v2_job_t *job, fee_v2_zone_state_t state)
{
    job->scan.state = state;
    job->stage = ST_SCAN_ROUTE;
}

static void replay_begin(fee_v2_job_t *job)
{
    job->data_end = FEE_V2_HEADER_BYTES;
    job->slot = (uint32_t)job->cfg->zone_bytes - FEE_V2_HEADER_BYTES - FEE_V2_INDEX_BYTES;
    job->records = 0U;
    job->next_key = 0U;
    job->digest = fee_v2_set_crc_begin(job->cfg, job->fingerprint);
    job->closed_tail = false;
    job->stage = ST_REPLAY_NEXT;
}

static void replay_next(fee_v2_job_t *job)
{
    if (job->slot < job->data_end + FEE_V2_GAP_BYTES) {
        range_begin(job, job->data_end, job->slot + FEE_V2_INDEX_BYTES, RANGE_GAP, ST_GAP_DONE);
        return;
    }
    if (!read_bytes(job, job->zone, job->slot, job->index, sizeof(job->index))) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    job->stage = ST_INDEX_CHECK;
}

static void check_index(fee_v2_job_t *job)
{
    bool no_commit = bytes_ff(job->index + FEE_V2_PHRASE_BYTES, FEE_V2_PHRASE_BYTES);
    if (no_commit && bytes_ff(job->index, FEE_V2_PHRASE_BYTES)) {
        range_begin(job, job->data_end, job->slot + FEE_V2_INDEX_BYTES, RANGE_GAP, ST_GAP_DONE);
        return;
    }
    if (!fee_v2_descriptor_decode(job->cfg, (uint16_t)job->slot, job->index,
            &job->key_index, &job->data_offset) || job->data_offset != job->data_end) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    if (no_commit) {
        job->stage = ST_INCOMPLETE_COMMIT;
        return;
    }
    job->checkpoint_record = job->records < job->scan.header.checkpoint_count;
    if (job->checkpoint_record && job->key_index < job->next_key) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    job->payload_cursor = job->data_offset;
    job->payload_remaining = job->cfg->keys[job->key_index].length;
    job->record_crc = fee_v2_record_crc_begin(job->cfg, job->fingerprint,
        &job->scan.header.identity, (uint16_t)job->slot, job->index);
    job->stage = ST_DIGEST_KEY;
}

/* One missing configured key per call, including long absent-key runs. */
static void digest_key_step(fee_v2_job_t *job)
{
    if (job->checkpoint_record) {
        if (job->next_key < job->key_index) {
            job->digest = fee_v2_set_crc_key(job->digest, &job->cfg->keys[job->next_key], false);
            ++job->next_key;
            return;
        }
        job->digest = fee_v2_set_crc_key(job->digest, &job->cfg->keys[job->key_index], true);
        ++job->next_key;
    }
    job->stage = ST_PAYLOAD_READ;
}

static void payload_step(fee_v2_job_t *job)
{
    uint32_t count = job->payload_remaining;
    if (count > sizeof(job->scratch)) {
        count = sizeof(job->scratch);
    }
    count = page_chunk(count, job->payload_cursor);
    if (!read_bytes(job, job->zone, job->payload_cursor, job->scratch, count)) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    job->record_crc = fee_v2_crc_update(job->record_crc, job->scratch, count);
    if (job->checkpoint_record) {
        job->digest = fee_v2_crc_update(job->digest, job->scratch, count);
    }
    job->payload_cursor += count;
    job->payload_remaining -= count;
    if (job->payload_remaining == 0U) {
        job->stage = ST_PADDING;
    }
}

static void padding_step(fee_v2_job_t *job)
{
    uint32_t end = (uint32_t)job->data_offset + padded_length(job->cfg->keys[job->key_index].length);
    uint32_t count = end - job->payload_cursor;
    if (count != 0U && (!read_bytes(job, job->zone, job->payload_cursor, job->scratch, count) ||
            !bytes_ff(job->scratch, count))) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    job->stage = ST_RECORD_COMMIT;
}

static void record_step(fee_v2_job_t *job)
{
    if (!fee_v2_record_crc_matches(job->index + FEE_V2_PHRASE_BYTES, job->record_crc)) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    job->map[job->key_index].data_offset = job->data_offset;
    job->map[job->key_index].slot_offset = (uint16_t)job->slot;
    ++job->records;
    job->data_end += padded_length(job->cfg->keys[job->key_index].length);
    job->slot -= FEE_V2_INDEX_BYTES;
    job->stage = ST_REPLAY_NEXT;
}

static void incomplete_tag_step(fee_v2_job_t *job)
{
    /* Reject plausible later REC2 tags in the orphan; one candidate per step. */
    if (job->later_slot < job->data_end) {
        job->closed_tail = true;
        job->stage = ST_DIGEST_END;
        return;
    }
    uint8_t tag[4];
    if (!read_bytes(job, job->zone, job->later_slot + 12U, tag, sizeof(tag)) ||
            memcmp(tag, "REC2", sizeof(tag)) == 0) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    job->later_slot -= FEE_V2_INDEX_BYTES;
}

static void digest_end_step(fee_v2_job_t *job)
{
    if (job->records < job->scan.header.checkpoint_count) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    if (job->next_key < job->cfg->key_count) {
        job->digest = fee_v2_set_crc_key(job->digest, &job->cfg->keys[job->next_key], false);
        ++job->next_key;
        return;
    }
    if (fee_v2_crc_finish(job->digest) != job->scan.header.checkpoint_digest ||
            (job->scan.header.identity.generation == 1U &&
             (job->records != job->scan.header.checkpoint_count || job->closed_tail))) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    job->scan.entries = job->records;
    job->scan.data_end = (uint16_t)job->data_end;
    job->scan.closed_tail = job->closed_tail;
    scan_finish(job, FEE_V2_ZONE_SEALED);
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
    return child->generation > 1U && child->parent == parent->zone &&
        child->parent_generation == parent->generation && child->generation - 1U == parent->generation;
}

static bool retire_link(const fee_v2_identity_t *current, const fee_v2_identity_t *previous, uint8_t oldest)
{
    if (current->generation == 2U) {
        return current->retire == FEE_V2_ABSENT_ZONE && current->retire_generation == 0U;
    }
    return current->retire == oldest && previous->parent == oldest &&
        current->retire_generation == previous->parent_generation;
}

static void historical_only(fee_v2_job_t *job, uint8_t candidate)
{
    job->working_mount.state = FEE_V2_MOUNT_HISTORICAL_ONLY;
    job->working_mount.historical = candidate;
    finish_clear(job, FEE_V2_STEP_DONE);
}

/* No more than three successful identities, duplicate generations fail closed. */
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

static void compare_start(fee_v2_job_t *job, uint8_t child, uint8_t parent)
{
    job->compare_child = child;
    job->compare_parent = parent;
    scan_start(job, parent, SCAN_COMPARE_PARENT);
}

static void classify_mount(fee_v2_job_t *job)
{
    fee_v2_mount_t *mount = &job->working_mount;
    uint8_t good[FEE_V2_ZONE_COUNT];
    unsigned count;
    if (!sort_sealed(mount, good, &count)) {
        mount->state = FEE_V2_MOUNT_UNKNOWN;
        finish_clear(job, FEE_V2_STEP_DONE);
        return;
    }
    job->newest = FEE_V2_ABSENT_ZONE;
    if (count != 0U) {
        job->newest = good[count - 1U];
    }
    unsigned blank_count = 0U;
    for (uint8_t i = 0U; i < FEE_V2_ZONE_COUNT; ++i) {
        if (mount->zones[i].state == FEE_V2_ZONE_UNKNOWN) {
            historical_only(job, job->newest);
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
        finish_clear(job, FEE_V2_STEP_DONE);
        return;
    }
    if (count < 2U) {
        historical_only(job, job->newest);
        return;
    }
    job->previous = good[count - 2U];
    job->third = (uint8_t)(0U + 1U + 2U - job->newest - job->previous);
    const fee_v2_scan_t *current = &mount->zones[job->newest];
    const fee_v2_scan_t *previous = &mount->zones[job->previous];
    const fee_v2_scan_t *peer = &mount->zones[job->third];
    const fee_v2_identity_t *c = &current->header.identity;
    const fee_v2_identity_t *p = &previous->header.identity;
    if (!linked(c, p) || !retire_link(c, p, job->third)) {
        historical_only(job, job->newest);
        return;
    }
    if (count == FEE_V2_ZONE_COUNT) {
        if (!linked(p, &peer->header.identity) || c->retire != job->third ||
                c->retire_generation != peer->header.identity.generation ||
                current->entries != current->header.checkpoint_count || current->closed_tail) {
            historical_only(job, job->newest);
            return;
        }
        job->pending_mount = FEE_V2_MOUNT_RETIRE_PENDING;
    } else if (peer->state == FEE_V2_ZONE_PREPARED) {
        const fee_v2_identity_t *candidate = &peer->header.identity;
        if (!linked(candidate, c) || candidate->retire != job->previous ||
                candidate->retire_generation != p->generation) {
            historical_only(job, job->newest);
            return;
        }
        job->pending_mount = FEE_V2_MOUNT_PRECOMMIT_PENDING;
    } else {
        if (peer->state != FEE_V2_ZONE_BLANK) {
            historical_only(job, job->newest);
            return;
        }
        job->pending_mount = FEE_V2_MOUNT_CURRENT;
    }
    job->compare_round = 0U;
    compare_start(job, job->newest, job->previous);
}

/* Parent map is rebuilt, then child checkpoint is streamed in configured order. */
static void compare_init(fee_v2_job_t *job)
{
    if (!same_scan(&job->working_mount.zones[job->compare_parent], &job->scan)) {
        historical_only(job, job->newest);
        return;
    }
    job->compare_slot = job->cfg->zone_bytes - FEE_V2_HEADER_BYTES - FEE_V2_INDEX_BYTES;
    job->compare_key = 0U;
    job->compare_entries = 0U;
    job->compare_loaded = false;
    job->stage = ST_COMPARE_KEY;
}

static void compare_finish(fee_v2_job_t *job)
{
    if (job->pending_mount == FEE_V2_MOUNT_RETIRE_PENDING && job->compare_round == 0U) {
        job->compare_round = 1U;
        compare_start(job, job->previous, job->third);
    } else {
        scan_start(job, job->newest, SCAN_FINAL_CURRENT);
    }
}

static void compare_key_step(fee_v2_job_t *job)
{
    uint16_t expected = job->working_mount.zones[job->compare_child].header.checkpoint_count;
    if (job->compare_key == job->cfg->key_count) {
        if (job->compare_entries == expected && !job->compare_loaded) {
            compare_finish(job);
        } else {
            historical_only(job, job->newest);
        }
        return;
    }
    if (!job->compare_loaded && job->compare_entries < expected) {
        uint8_t desc[FEE_V2_PHRASE_BYTES];
        if (!read_bytes(job, job->compare_child, job->compare_slot, desc, sizeof(desc)) ||
                !fee_v2_descriptor_decode(job->cfg, job->compare_slot, desc,
                    &job->compare_child_key, &job->compare_child_offset)) {
            historical_only(job, job->newest);
            return;
        }
        job->compare_loaded = true;
        return;
    }
    uint16_t key = job->compare_key;
    bool parent_present = job->map[key].data_offset != FEE_V2_ABSENT_OFFSET;
    bool child_present = job->compare_loaded && job->compare_child_key == key;
    if (parent_present != child_present || (job->compare_loaded && job->compare_child_key < key)) {
        historical_only(job, job->newest);
        return;
    }
    if (!child_present) {
        ++job->compare_key;
        return;
    }
    job->compare_shift = 0U;
    job->stage = ST_COMPARE_FIRST;
}

static void compare_first(fee_v2_job_t *job)
{
    uint16_t key = job->compare_key;
    uint32_t count = (uint32_t)job->cfg->keys[key].length - job->compare_shift;
    if (count > sizeof(job->scratch)) {
        count = sizeof(job->scratch);
    }
    count = page_chunk(count, (uint32_t)job->map[key].data_offset + job->compare_shift);
    count = page_chunk(count, (uint32_t)job->compare_child_offset + job->compare_shift);
    if (!read_bytes(job, job->compare_parent,
            (uint32_t)job->map[key].data_offset + job->compare_shift, job->scratch, count)) {
        historical_only(job, job->newest);
        return;
    }
    job->compare_count = (uint16_t)count;
    job->stage = ST_COMPARE_SECOND;
}

static void compare_second(fee_v2_job_t *job)
{
    if (!read_bytes(job, job->compare_child, (uint32_t)job->compare_child_offset + job->compare_shift,
            job->peer, job->compare_count) ||
            memcmp(job->scratch, job->peer, job->compare_count) != 0) {
        historical_only(job, job->newest);
        return;
    }
    job->compare_shift += job->compare_count;
    if (job->compare_shift == job->cfg->keys[job->compare_key].length) {
        ++job->compare_key;
        ++job->compare_entries;
        job->compare_slot -= FEE_V2_INDEX_BYTES;
        job->compare_loaded = false;
        job->stage = ST_COMPARE_KEY;
    } else {
        job->stage = ST_COMPARE_FIRST;
    }
}

static void scan_route(fee_v2_job_t *job)
{
    switch (job->scan_purpose) {
    case SCAN_SINGLE:
        if (job->scan.state == FEE_V2_ZONE_SEALED) {
            end_job(job, FEE_V2_STEP_DONE);
        } else {
            finish_clear(job, FEE_V2_STEP_DONE);
        }
        break;
    case SCAN_INITIAL:
        job->working_mount.zones[job->zone] = job->scan;
        if (job->zone + 1U < FEE_V2_ZONE_COUNT) {
            scan_start(job, (uint8_t)(job->zone + 1U), SCAN_INITIAL);
        } else {
            job->stage = ST_CLASSIFY;
        }
        break;
    case SCAN_COMPARE_PARENT:
        compare_init(job);
        break;
    case SCAN_FINAL_CURRENT:
        if (!same_scan(&job->working_mount.zones[job->newest], &job->scan)) {
            historical_only(job, job->newest);
            break;
        }
        job->working_mount.state = (fee_v2_mount_state_t)job->pending_mount;
        job->working_mount.current = job->newest;
        job->working_mount.previous = job->previous;
        if (job->pending_mount == FEE_V2_MOUNT_RETIRE_PENDING) {
            job->working_mount.retire = job->third; /* Evidence only. */
        }
        end_job(job, FEE_V2_STEP_DONE);
        break;
    default:
        finish_clear(job, FEE_V2_STEP_INVALID);
        break;
    }
}

static void header_tail_check(fee_v2_job_t *job)
{
    fee_v2_header_t tail;
    fee_v2_header_state_t b = fee_v2_decode_verified_header(job->cfg, job->fingerprint,
        job->zone, job->tail, &tail);
    if (b != (fee_v2_header_state_t)job->header_state || b == FEE_V2_HEADER_INVALID ||
            memcmp(job->front, job->tail, 48U) != 0) {
        clear_scan(&job->scan);
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    if (b == FEE_V2_HEADER_PREPARED) {
        job->stage = ST_PREP_FRONT_SEAL;
        return;
    }
    if (memcmp(job->front, job->tail, FEE_V2_HEADER_BYTES) != 0) {
        scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        return;
    }
    replay_begin(job);
}

/* Each case advances one work unit, never falling through into a second callback. */
fee_v2_step_t fee_v2_job_step(fee_v2_job_t *job)
{
    if (job == NULL) {
        return FEE_V2_STEP_INVALID;
    }
    if (!active(job)) {
        if (job->status == FEE_V2_STEP_BUSY) {
            return FEE_V2_STEP_INVALID;
        }
        return job->status;
    }

    const uint32_t span = job->cfg->zone_bytes;
    switch (job->stage) {
    case ST_CONFIG_BEGIN:
        if (fee_v2_config_begin(job->cfg, &job->config)) {
            job->stage = ST_CONFIG_KEY;
        } else {
            finish_clear(job, FEE_V2_STEP_INVALID);
        }
        break;
    case ST_CONFIG_KEY: {
        fee_v2_config_step_t state = fee_v2_config_step(job->cfg, &job->config, &job->fingerprint);
        if (state == FEE_V2_CONFIG_INVALID) {
            finish_clear(job, FEE_V2_STEP_INVALID);
        } else if (state == FEE_V2_CONFIG_VALID) {
            if (job->mount_out != NULL) {
                scan_start(job, 0U, SCAN_INITIAL);
            } else {
                scan_start(job, job->zone, SCAN_SINGLE);
            }
        }
        break;
    }
    case ST_SCAN_CLEAR:
        if (clear_next(job)) {
            range_begin(job, 0U, span, RANGE_PROBE_ONLY, ST_SCAN_PROBE_DONE);
        }
        break;
    case ST_RANGE_READ:
        range_read_step(job);
        break;
    case ST_RANGE_PROBE:
        range_probe_step(job);
        break;
    case ST_SCAN_PROBE_DONE:
        if (job->range_result == GAP_UNKNOWN) {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        } else if (job->range_result == GAP_ERASED) {
            range_begin(job, 0U, span, RANGE_READ_ONLY, ST_SCAN_BLANK_DONE);
        } else {
            job->stage = ST_HEADER_FRONT;
        }
        break;
    case ST_SCAN_BLANK_DONE:
        if (job->range_result == GAP_ERASED) {
            scan_finish(job, FEE_V2_ZONE_BLANK);
        } else {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        }
        break;
    case ST_HEADER_FRONT:
        if (read_bytes(job, job->zone, 0U, job->front, sizeof(job->front))) {
            job->stage = ST_HEADER_FRONT_CHECK;
        } else {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        }
        break;
    case ST_HEADER_FRONT_CHECK: {
        fee_v2_header_state_t a = fee_v2_decode_verified_header(job->cfg, job->fingerprint,
            job->zone, job->front, &job->scan.header);
        if (a == FEE_V2_HEADER_INVALID) {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        } else {
            job->header_state = (uint8_t)a;
            job->stage = ST_HEADER_TAIL;
        }
        break;
    }
    case ST_HEADER_TAIL:
        if (read_bytes(job, job->zone, span - FEE_V2_HEADER_BYTES, job->tail, sizeof(job->tail))) {
            job->stage = ST_HEADER_TAIL_CHECK;
        } else {
            clear_scan(&job->scan);
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        }
        break;
    case ST_HEADER_TAIL_CHECK:
        header_tail_check(job);
        break;
    case ST_PREP_FRONT_SEAL:
        if (probe_bytes(job, job->zone, 56U, 8U) == FEE_V2_PROBE_BLANK) {
            job->stage = ST_PREP_TAIL_SEAL;
        } else {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        }
        break;
    case ST_PREP_TAIL_SEAL:
        if (probe_bytes(job, job->zone, span - FEE_V2_HEADER_BYTES + 56U, 8U) == FEE_V2_PROBE_BLANK) {
            range_begin(job, FEE_V2_HEADER_BYTES, span - FEE_V2_HEADER_BYTES,
                RANGE_READ_ONLY, ST_PREP_BODY_DONE);
        } else {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        }
        break;
    case ST_PREP_BODY_DONE:
        if (job->range_result == GAP_UNKNOWN) {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        } else {
            scan_finish(job, FEE_V2_ZONE_PREPARED);
        }
        break;
    case ST_REPLAY_NEXT:
        replay_next(job);
        break;
    case ST_INDEX_CHECK:
        check_index(job);
        break;
    case ST_DIGEST_KEY:
        digest_key_step(job);
        break;
    case ST_PAYLOAD_READ:
        payload_step(job);
        break;
    case ST_PADDING:
        padding_step(job);
        break;
    case ST_RECORD_COMMIT:
        record_step(job);
        break;
    case ST_INCOMPLETE_COMMIT:
        if (probe_bytes(job, job->zone, job->slot + FEE_V2_PHRASE_BYTES,
                FEE_V2_PHRASE_BYTES) == FEE_V2_PROBE_BLANK) {
            uint32_t end = (uint32_t)job->data_offset + padded_length(job->cfg->keys[job->key_index].length);
            range_begin(job, end, job->slot, RANGE_GAP, ST_INCOMPLETE_GAP_DONE);
        } else {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        }
        break;
    case ST_INCOMPLETE_GAP_DONE:
        if (job->range_result == GAP_ERASED) {
            uint32_t end = (uint32_t)job->data_offset + padded_length(job->cfg->keys[job->key_index].length);
            range_begin(job, job->data_offset, end, RANGE_READ_ONLY, ST_INCOMPLETE_BODY_DONE);
        } else {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        }
        break;
    case ST_INCOMPLETE_BODY_DONE:
        if (job->range_result == GAP_UNKNOWN) {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        } else {
            job->later_slot = job->slot - FEE_V2_INDEX_BYTES;
            job->stage = ST_INCOMPLETE_TAG;
        }
        break;
    case ST_INCOMPLETE_TAG:
        incomplete_tag_step(job);
        break;
    case ST_GAP_DONE:
        if (job->range_result == GAP_UNKNOWN || job->range_result == GAP_DIRTY) {
            scan_finish(job, FEE_V2_ZONE_UNKNOWN);
        } else {
            job->closed_tail = job->range_result == GAP_USED_FF;
            job->stage = ST_DIGEST_END;
        }
        break;
    case ST_DIGEST_END:
        digest_end_step(job);
        break;
    case ST_SCAN_ROUTE:
        scan_route(job);
        break;
    case ST_CLASSIFY:
        classify_mount(job);
        break;
    case ST_COMPARE_KEY:
        compare_key_step(job);
        break;
    case ST_COMPARE_FIRST:
        compare_first(job);
        break;
    case ST_COMPARE_SECOND:
        compare_second(job);
        break;
    case ST_FINISH_CLEAR:
        if (clear_next(job)) {
            end_job(job, job->terminal);
        }
        break;
    default:
        finish_clear(job, FEE_V2_STEP_INVALID);
        break;
    }
    return job->status;
}

/* Legacy synchronous wrappers are offline-only. Unlike begin/step they
 * deliberately clear the entire supplied map capacity, including surplus entries. */
static void clear_all(fee_v2_ref_t *map, size_t count)
{
    if (map != NULL) {
        for (size_t i = 0; i < count; ++i) {
            clear_ref(&map[i]);
        }
    }
}

static bool run_sync(fee_v2_job_t *job)
{
    fee_v2_step_t state;
    do {
        state = fee_v2_job_step(job);
    } while (state == FEE_V2_STEP_BUSY);
    return state == FEE_V2_STEP_DONE;
}

bool fee_v2_scan_zone(const fee_v2_config_t *cfg, const fee_v2_io_t *io, uint8_t zone,
    fee_v2_ref_t *map, size_t map_count, fee_v2_scan_t *result)
{
    fee_v2_job_t job = {0};
    clear_all(map, map_count);
    if (result != NULL) {
        clear_scan(result);
    }
    if (cfg == NULL || map_count < cfg->key_count ||
            !fee_v2_scan_begin(&job, cfg, io, zone, map, cfg->key_count, result)) {
        return false;
    }
    return run_sync(&job);
}

bool fee_v2_mount(const fee_v2_config_t *cfg, const fee_v2_io_t *io,
    fee_v2_ref_t *map, size_t map_count, fee_v2_mount_t *result)
{
    fee_v2_job_t job = {0};
    clear_all(map, map_count);
    if (result != NULL) {
        mount_init(result);
    }
    if (cfg == NULL || map_count < cfg->key_count ||
            !fee_v2_mount_begin(&job, cfg, io, map, cfg->key_count, result)) {
        return false;
    }
    return run_sync(&job);
}
