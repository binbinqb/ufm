/**
 * @file    fee_v2_append.c
 * @brief   Execute one private append after a fresh independently verified mount.
 * @details Stable exclusive caller ownership; at most one callback each step.
 *          No GC, erase, retry, configuration or production registration.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
/*
 * fee_v2_append_begin -> fee_v2_mount_begin()
 * fee_v2_append_step -> fee_v2_job_step(), admit_record(), make_data_phrase(),
 *                       probe_phrase(), program_phrase(), verify_data(),
 *                       verify_descriptor(), verify_commit().
 * fee_v2_append_cancel -> finish_clear(); finish_success() publishes the one map.
 *
 * MOUNT -> ADMIT -> DATA -> VERIFY -> DESCRIPTOR -> COMMIT -> SUCCESS.
 * Any refusal/error/cancel closes the transaction and clears the work map.
 */
#include "fee_v2_append.h"
#include <string.h>

typedef enum {
    APP_IDLE = 0, /* Zero-initialized job is idle, despite BUSY=0. */
    APP_MOUNT,
    APP_ADMIT,
    APP_DATA_PREP, APP_DATA_PROBE, APP_DATA_PROGRAM, APP_DATA_VERIFY,
    APP_DESC_PROBE, APP_DESC_PROGRAM, APP_DESC_VERIFY,
    APP_COMMIT_PROBE, APP_COMMIT_PROGRAM, APP_COMMIT_VERIFY,
    APP_FINISH_CLEAR
} append_stage_t;

static bool active(const fee_v2_append_job_t *job)
{
    return job != NULL && job->stage != APP_IDLE && job->status == FEE_V2_APPEND_BUSY;
}

static void reset_result(fee_v2_append_result_t *result)
{
    memset(result, 0, sizeof(*result));
    result->status = FEE_V2_APPEND_REJECTED;
    result->last_program = FEE_V2_PROGRAM_REJECTED;
    result->mount.state = FEE_V2_MOUNT_INVALID_CONFIG;
    result->mount.current = FEE_V2_ABSENT_ZONE;
    result->mount.previous = FEE_V2_ABSENT_ZONE;
    result->mount.historical = FEE_V2_ABSENT_ZONE;
    result->mount.retire = FEE_V2_ABSENT_ZONE;
    for (unsigned i = 0U; i < FEE_V2_ZONE_COUNT; ++i) {
        result->mount.zones[i].header.identity.zone = FEE_V2_ABSENT_ZONE;
        result->mount.zones[i].header.identity.parent = FEE_V2_ABSENT_ZONE;
        result->mount.zones[i].header.identity.retire = FEE_V2_ABSENT_ZONE;
        result->mount.zones[i].closed_tail = true;
    }
}

bool fee_v2_append_begin(fee_v2_append_job_t *job, const fee_v2_config_t *cfg,
    const fee_v2_append_io_t *io, fee_v2_ref_t *map, size_t map_count, uint16_t key,
    const uint8_t *payload, uint16_t length, fee_v2_append_result_t *result)
{
    if (active(job)) {
        return false;
    }
    if (result != NULL) {
        reset_result(result);
    }
    if (job == NULL) {
        return false;
    }
    memset(job, 0, sizeof(*job));
    job->status = FEE_V2_APPEND_REJECTED;
    job->last_program = FEE_V2_PROGRAM_REJECTED;
    if (cfg == NULL || io == NULL || io->program == NULL || result == NULL ||
            payload == NULL || length == 0U || map == NULL ||
            map_count == 0U || map_count != cfg->key_count || map_count > FEE_V2_MAX_KEYS) {
        return false;
    }
    if (!fee_v2_mount_begin(&job->mount_job, cfg, &io->observe, map, map_count, &job->mounted)) {
        return false;
    }

    job->cfg = cfg;
    job->io = io;
    job->map = map;
    job->map_count = (uint16_t)map_count;
    job->payload = payload;
    job->length = length;
    job->key = key;
    job->result = result;
    job->stage = APP_MOUNT;
    job->status = FEE_V2_APPEND_BUSY;
    result->status = FEE_V2_APPEND_BUSY;
    return true;
}

static void publish_terminal(fee_v2_append_job_t *job, fee_v2_append_status_t status)
{
    job->result->program_attempted = job->program_attempted;
    job->result->media_may_have_changed = job->media_may_have_changed;
    job->result->commit_attempted = job->commit_attempted;
    job->result->last_program = job->last_program;
    if (status == FEE_V2_APPEND_SUCCESS) {
        job->result->mount = job->mounted;
    }
    job->result->status = status;
    job->status = status;
    job->stage = APP_IDLE;
}

/* No callbacks occur during cleanup. The caller map cannot be used before terminal. */
static void finish_clear(fee_v2_append_job_t *job, fee_v2_append_status_t status)
{
    job->terminal = status;
    job->clear_cursor = 0U;
    job->stage = APP_FINISH_CLEAR;
}

static void finish_precommit_failure(fee_v2_append_job_t *job)
{
    if (job->media_may_have_changed) {
        finish_clear(job, FEE_V2_APPEND_FAILED);
    } else {
        finish_clear(job, FEE_V2_APPEND_REJECTED);
    }
}

static void clear_step(fee_v2_append_job_t *job)
{
    if (job->clear_cursor < job->map_count) {
        fee_v2_ref_t *ref = &job->map[job->clear_cursor];
        ref->data_offset = FEE_V2_ABSENT_OFFSET;
        ref->slot_offset = FEE_V2_ABSENT_OFFSET;
        ++job->clear_cursor;
        return;
    }
    publish_terminal(job, job->terminal);
}

bool fee_v2_append_cancel(fee_v2_append_job_t *job)
{
    if (!active(job)) {
        return false;
    }
    if (job->stage == APP_FINISH_CLEAR) {
        return job->cancel_requested;
    }
    job->cancel_requested = true;
    /* An unfinished embedded read-only job is abandoned; it has no pending
     * program or erase callback. Its map is cleared by this append job. */
    if (job->commit_may_have_launched) {
        finish_clear(job, FEE_V2_APPEND_UNKNOWN);
    } else {
        finish_clear(job, FEE_V2_APPEND_CANCELLED);
    }
    return true;
}

static bool mount_admissible(const fee_v2_mount_t *mount)
{
    if (mount->state != FEE_V2_MOUNT_CURRENT || mount->current >= FEE_V2_ZONE_COUNT ||
            mount->previous >= FEE_V2_ZONE_COUNT || mount->current == mount->previous ||
            mount->retire != FEE_V2_ABSENT_ZONE) {
        return false;
    }
    const fee_v2_scan_t *current = &mount->zones[mount->current];
    const fee_v2_scan_t *previous = &mount->zones[mount->previous];
    uint8_t spare = (uint8_t)(0U + 1U + 2U - mount->current - mount->previous);
    return current->state == FEE_V2_ZONE_SEALED && !current->closed_tail &&
        current->header.identity.generation != UINT64_MAX &&
        previous->state == FEE_V2_ZONE_SEALED && mount->zones[spare].state == FEE_V2_ZONE_BLANK;
}

/* Consume only evidence from this job's fresh mount. The format helper checks
 * the exact physical key, length, slot alignment and reserved gap. */
static bool admit_record(fee_v2_append_job_t *job)
{
    if (!mount_admissible(&job->mounted)) {
        return false;
    }
    job->zone = job->mounted.current;
    const fee_v2_scan_t *current = &job->mounted.zones[job->zone];
    uint32_t first_slot = (uint32_t)job->cfg->zone_bytes - FEE_V2_HEADER_BYTES - FEE_V2_INDEX_BYTES;
    uint32_t used_slots = (uint32_t)current->entries * FEE_V2_INDEX_BYTES;
    if (used_slots > first_slot) {
        return false;
    }
    job->slot = (uint16_t)(first_slot - used_slots);
    job->data_offset = current->data_end;
    if (!fee_v2_descriptor_encode(job->cfg, job->slot, job->key, job->data_offset,
            job->length, job->index, &job->key_index)) {
        return false;
    }
    uint32_t aligned = ((uint32_t)job->length + 7U) & ~7U;
    if (aligned > UINT16_MAX) {
        return false;
    }
    job->aligned_length = (uint16_t)aligned;
    job->record_crc = fee_v2_record_crc_begin(job->cfg, job->mount_job.fingerprint,
        &current->header.identity, job->slot, job->index);
    job->cursor = 0U;
    return true;
}

static bool valid_phrase(const fee_v2_append_job_t *job, uint16_t offset)
{
    return job->zone < FEE_V2_ZONE_COUNT && offset % FEE_V2_PHRASE_BYTES == 0U &&
        (uint32_t)offset + FEE_V2_PHRASE_BYTES <= job->cfg->zone_bytes;
}

static bool probe_phrase(fee_v2_append_job_t *job, uint16_t offset)
{
    if (!valid_phrase(job, offset)) {
        finish_precommit_failure(job);
        return false;
    }
    fee_v2_probe_t state = job->io->observe.probe(job->io->observe.context,
        job->zone, offset, FEE_V2_PHRASE_BYTES);
    if (state != FEE_V2_PROBE_BLANK) {
        finish_precommit_failure(job);
        return false;
    }
    return true;
}

/* Only called after a successful adjacent probe step under exclusive ownership. */
static bool program_phrase(fee_v2_append_job_t *job, uint16_t offset,
    const uint8_t phrase[FEE_V2_PHRASE_BYTES], bool commit)
{
    if (!valid_phrase(job, offset)) {
        finish_precommit_failure(job);
        return false;
    }
    job->program_attempted = true;
    if (commit) {
        job->commit_attempted = true;
    }
    fee_v2_program_result_t result = job->io->program(job->io->observe.context,
        job->zone, offset, phrase);
    /* An out-of-contract reply cannot establish that no command launched. */
    switch (result) {
    case FEE_V2_PROGRAM_OK:
    case FEE_V2_PROGRAM_REJECTED:
    case FEE_V2_PROGRAM_FAILED:
    case FEE_V2_PROGRAM_UNKNOWN:
        break;
    default:
        result = FEE_V2_PROGRAM_UNKNOWN;
        break;
    }
    job->last_program = result;
    if (result != FEE_V2_PROGRAM_REJECTED) {
        job->media_may_have_changed = true;
        if (commit) {
            job->commit_may_have_launched = true;
        }
    }
    if (result == FEE_V2_PROGRAM_OK) {
        return true;
    }
    if (result == FEE_V2_PROGRAM_UNKNOWN || job->commit_may_have_launched) {
        finish_clear(job, FEE_V2_APPEND_UNKNOWN);
    } else {
        finish_precommit_failure(job);
    }
    return false;
}

static bool read_phrase(const fee_v2_append_job_t *job, uint16_t offset, uint8_t bytes[FEE_V2_PHRASE_BYTES])
{
    if (!valid_phrase(job, offset)) {
        return false;
    }
    return job->io->observe.read(job->io->observe.context, job->zone, offset, bytes, FEE_V2_PHRASE_BYTES);
}

/* Assemble one aligned phrase from immutable caller storage. */
static uint16_t make_data_phrase(fee_v2_append_job_t *job)
{
    uint16_t count = job->length - job->cursor;
    if (count > FEE_V2_PHRASE_BYTES) {
        count = FEE_V2_PHRASE_BYTES;
    }
    memset(job->phrase, 0xff, sizeof(job->phrase));
    memcpy(job->phrase, job->payload + job->cursor, count);
    return count;
}

static bool all_ff(const uint8_t bytes[FEE_V2_PHRASE_BYTES])
{
    for (unsigned i = 0U; i < FEE_V2_PHRASE_BYTES; ++i) {
        if (bytes[i] != 0xffU) {
            return false;
        }
    }
    return true;
}

static void advance_data(fee_v2_append_job_t *job)
{
    job->cursor += FEE_V2_PHRASE_BYTES;
    if (job->cursor == job->aligned_length) {
        job->cursor = 0U;
        job->stage = APP_DATA_VERIFY;
    } else {
        job->stage = APP_DATA_PREP;
    }
}

static void verify_data(fee_v2_append_job_t *job)
{
    uint8_t bytes[FEE_V2_PHRASE_BYTES];
    uint16_t count = make_data_phrase(job);
    if (!read_phrase(job, (uint16_t)(job->data_offset + job->cursor), bytes) ||
            memcmp(bytes, job->phrase, sizeof(bytes)) != 0) {
        finish_precommit_failure(job);
        return;
    }
    /* CRC covers actual verified logical bytes only; FF padding is compared too. */
    job->record_crc = fee_v2_crc_update(job->record_crc, bytes, count);
    job->cursor += FEE_V2_PHRASE_BYTES;
    if (job->cursor == job->aligned_length) {
        fee_v2_record_commit_encode(job->record_crc, job->index + FEE_V2_PHRASE_BYTES);
        job->stage = APP_DESC_PROBE;
    }
}

static void verify_descriptor(fee_v2_append_job_t *job)
{
    uint8_t bytes[FEE_V2_PHRASE_BYTES];
    if (!read_phrase(job, job->slot, bytes) || memcmp(bytes, job->index, sizeof(bytes)) != 0) {
        finish_precommit_failure(job);
        return;
    }
    job->stage = APP_COMMIT_PROBE;
}

static void finish_success(fee_v2_append_job_t *job)
{
    fee_v2_scan_t *current = &job->mounted.zones[job->zone];
    job->map[job->key_index].data_offset = job->data_offset;
    job->map[job->key_index].slot_offset = job->slot;
    ++current->entries;
    current->data_end = (uint16_t)(job->data_offset + job->aligned_length);
    /* No other phrase was modified under exclusive ownership; checkpoint,
     * previous and spare remain as freshly verified. */
    publish_terminal(job, FEE_V2_APPEND_SUCCESS);
}

static void verify_commit(fee_v2_append_job_t *job)
{
    uint8_t bytes[FEE_V2_PHRASE_BYTES];
    if (!read_phrase(job, (uint16_t)(job->slot + FEE_V2_PHRASE_BYTES), bytes) ||
            memcmp(bytes, job->index + FEE_V2_PHRASE_BYTES, sizeof(bytes)) != 0) {
        finish_clear(job, FEE_V2_APPEND_UNKNOWN);
        return;
    }
    finish_success(job);
}

/* Each case performs no callback or one checked callback, never a second one. */
fee_v2_append_status_t fee_v2_append_step(fee_v2_append_job_t *job)
{
    if (job == NULL) {
        return FEE_V2_APPEND_REJECTED;
    }
    if (!active(job)) {
        if (job->status == FEE_V2_APPEND_BUSY) {
            return FEE_V2_APPEND_REJECTED;
        }
        return job->status;
    }

    switch (job->stage) {
    case APP_MOUNT: {
        fee_v2_step_t state = fee_v2_job_step(&job->mount_job);
        if (state == FEE_V2_STEP_DONE) {
            job->stage = APP_ADMIT;
        } else if (state != FEE_V2_STEP_BUSY) {
            finish_precommit_failure(job);
        }
        break;
    }
    case APP_ADMIT:
        if (admit_record(job)) {
            job->stage = APP_DATA_PREP;
        } else {
            finish_precommit_failure(job);
        }
        break;
    case APP_DATA_PREP:
        (void)make_data_phrase(job);
        job->stage = APP_DATA_PROBE;
        break;
    case APP_DATA_PROBE:
        if (probe_phrase(job, (uint16_t)(job->data_offset + job->cursor))) {
            if (all_ff(job->phrase)) {
                advance_data(job);
            } else {
                job->stage = APP_DATA_PROGRAM;
            }
        }
        break;
    case APP_DATA_PROGRAM:
        if (program_phrase(job, (uint16_t)(job->data_offset + job->cursor), job->phrase, false)) {
            advance_data(job);
        }
        break;
    case APP_DATA_VERIFY:
        verify_data(job);
        break;
    case APP_DESC_PROBE:
        if (probe_phrase(job, job->slot)) {
            job->stage = APP_DESC_PROGRAM;
        }
        break;
    case APP_DESC_PROGRAM:
        if (program_phrase(job, job->slot, job->index, false)) {
            job->stage = APP_DESC_VERIFY;
        }
        break;
    case APP_DESC_VERIFY:
        verify_descriptor(job);
        break;
    case APP_COMMIT_PROBE:
        if (probe_phrase(job, (uint16_t)(job->slot + FEE_V2_PHRASE_BYTES))) {
            job->stage = APP_COMMIT_PROGRAM;
        }
        break;
    case APP_COMMIT_PROGRAM:
        if (program_phrase(job, (uint16_t)(job->slot + FEE_V2_PHRASE_BYTES),
                job->index + FEE_V2_PHRASE_BYTES, true)) {
            job->stage = APP_COMMIT_VERIFY;
        }
        break;
    case APP_COMMIT_VERIFY:
        verify_commit(job);
        break;
    case APP_FINISH_CLEAR:
        clear_step(job);
        break;
    default:
        if (job->commit_may_have_launched) {
            finish_clear(job, FEE_V2_APPEND_UNKNOWN);
        } else {
            finish_precommit_failure(job);
        }
        break;
    }
    return job->status;
}
