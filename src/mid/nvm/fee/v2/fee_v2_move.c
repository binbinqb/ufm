/**
 * @file fee_v2_move.c
 * @brief Copy verified records into a blank zone without erasing either ancestor.
 * @details 将本代已提交的最新记录搬到空白区，旧两区始终只读。
 * @par Status
 * Experimental, FEE03c-2b.
 * @date 2026-12-27
 *
 * 挂载 -> 双准备头 -> 搬运 -> 逐条对照 -> 判空间隙 -> 双摘要 -> 双封印 -> 重新挂载
 *                       每段先判空，再写入，最后读回。对照时只读。
 */
#include "fee_v2_move.h"
#include <string.h>

enum {
    MOVE_MOUNT, MOVE_PREPARE, MOVE_KEY, MOVE_DATA, MOVE_COMMIT,
    MOVE_GAP, MOVE_GAP_READ, MOVE_SUMMARY, MOVE_SEAL, MOVE_REMOUNT, MOVE_CONFIRM,
    MOVE_PROBE, MOVE_PROGRAM, MOVE_READBACK, MOVE_CLEAR
};

bool fee_v2_move_begin(fee_v2_move_t *job, const fee_v2_config_t *cfg,
    const fee_v2_append_io_t *io, fee_v2_ref_t *map, size_t count)
{
    if (job == NULL || job->status == FEE_V2_MOVE_BUSY) {
        return false;
    }
    memset(job, 0, sizeof(*job));
    if (io == NULL || io->program == NULL) {
        return false;
    }
    if (!fee_v2_mount_begin(&job->scan, cfg, &io->observe, map, count, &job->mount)) {
        return false;
    }
    job->cfg = cfg;
    job->io = io;
    job->map = map;
    job->stage = MOVE_MOUNT;
    job->status = FEE_V2_MOVE_BUSY;
    return true;
}

static void stop_move(fee_v2_move_t *job, fee_v2_move_status_t reason)
{
    /* 单端封印也可能影响冷启判定，不能承诺已回滚。 */
    if (job->seal_started) {
        reason = FEE_V2_MOVE_UNKNOWN;
    } else if (reason == FEE_V2_MOVE_FAILED && !job->changed) {
        reason = FEE_V2_MOVE_REJECTED;
    }
    job->terminal = reason;
    job->key = 0U;
    job->stage = MOVE_CLEAR;
}

bool fee_v2_move_cancel(fee_v2_move_t *job)
{
    if (job == NULL || job->status != FEE_V2_MOVE_BUSY || job->stage == MOVE_CLEAR) {
        return false;
    }
    stop_move(job, FEE_V2_MOVE_CANCELLED);
    return true;
}

static bool select_target(fee_v2_move_t *job)
{
    const fee_v2_mount_t *mount = &job->mount;
    if (mount->state != FEE_V2_MOUNT_CURRENT) {
        return false;
    }
    fee_v2_identity_t *id = &job->header.identity;
    id->parent = mount->current;
    id->retire = mount->previous;
    if (id->parent >= FEE_V2_ZONE_COUNT || id->retire >= FEE_V2_ZONE_COUNT) {
        return false;
    }
    id->parent_generation = mount->zones[id->parent].header.identity.generation;
    id->retire_generation = mount->zones[id->retire].header.identity.generation;
    if (id->parent_generation >= UINT64_MAX - 1U) {
        return false;
    }
    id->generation = id->parent_generation + 1U;
    /* 挂载已验证全键容量和最大待写空间。允许从封尾的父区搬运。 */
    for (uint8_t zone = 0U; zone < FEE_V2_ZONE_COUNT; ++zone) {
        if (mount->zones[zone].state == FEE_V2_ZONE_BLANK) {
            id->zone = zone;
            return fee_v2_encode_verified_header(job->cfg, job->scan.fingerprint,
                &job->header, job->encoded);
        }
    }
    return false;
}

static void queue_phrase(fee_v2_move_t *job, uint16_t address, uint8_t next)
{
    job->address = address;
    job->next = next;
    job->stage = MOVE_PROBE;
    if (job->comparing) {
        job->stage = MOVE_READBACK;
    }
}

static void probe_phrase(fee_v2_move_t *job)
{
    const fee_v2_io_t *io = &job->io->observe;
    if (io->probe(io->context, job->header.identity.zone, job->address, 8U) != FEE_V2_PROBE_BLANK) {
        stop_move(job, FEE_V2_MOVE_FAILED);
        return;
    }
    /* 全 FF 也必须判空和回读，仅省略编程。 */
    job->stage = MOVE_READBACK;
    for (unsigned i = 0; i < sizeof(job->phrase); ++i) {
        if (job->phrase[i] != 0xffU) {
            job->stage = MOVE_PROGRAM;
            break;
        }
    }
}

static void program_phrase(fee_v2_move_t *job)
{
    fee_v2_program_result_t result = job->io->program(job->io->observe.context,
        job->header.identity.zone, job->address, job->phrase);
    if (result == FEE_V2_PROGRAM_REJECTED) {
        stop_move(job, FEE_V2_MOVE_FAILED);
        return;
    }
    job->changed = true;
    if (job->address == 56U) {
        job->seal_started = true;
    }
    if (result == FEE_V2_PROGRAM_OK) {
        job->stage = MOVE_READBACK;
    } else if (result == FEE_V2_PROGRAM_FAILED) {
        stop_move(job, FEE_V2_MOVE_FAILED);
    } else {
        stop_move(job, FEE_V2_MOVE_UNKNOWN);
    }
}

static void readback(fee_v2_move_t *job)
{
    const fee_v2_io_t *io = &job->io->observe;
    uint8_t bytes[8];
    if (!io->read(io->context, job->header.identity.zone, job->address, bytes, 8U) ||
        memcmp(bytes, job->phrase, 8U) != 0) {
        stop_move(job, FEE_V2_MOVE_FAILED);
        return;
    }
    job->stage = job->next;
}

static void start_records(fee_v2_move_t *job)
{
    job->key = 0U;
    job->data = FEE_V2_HEADER_BYTES;
    job->slot = job->cfg->zone_bytes - FEE_V2_HEADER_BYTES - FEE_V2_INDEX_BYTES;
    job->digest = fee_v2_set_crc_begin(job->cfg, job->scan.fingerprint);
    job->stage = MOVE_KEY;
}

static void write_header(fee_v2_move_t *job)
{
    /* 前 48 字节先写首头再写尾头。摘要和封印分别成对写入。 */
    uint16_t base = 0U;
    if (job->mirror != 0U) {
        base = job->cfg->zone_bytes - FEE_V2_HEADER_BYTES;
    }
    uint16_t pos = job->cursor;
    uint8_t next = job->stage;
    memcpy(job->phrase, job->encoded + pos, 8U);
    if (pos < 40U) {
        job->cursor += 8U;
    } else if (job->mirror == 0U) {
        job->mirror = 1U;
        if (pos == 40U) {
            job->cursor = 0U;
        }
    } else {
        job->mirror = 0U;
        if (pos == 40U) {
            start_records(job);
            next = MOVE_KEY;
        } else if (pos == 48U) {
            job->cursor = 56U;
            next = MOVE_SEAL;
        } else {
            next = MOVE_REMOUNT;
        }
    }
    queue_phrase(job, base + pos, next);
}

static void next_key(fee_v2_move_t *job)
{
    if (job->key == job->cfg->key_count) {
        uint32_t digest = fee_v2_crc_finish(job->digest);
        if (!job->comparing) {
            job->header.checkpoint_digest = digest;
            job->comparing = true;
            start_records(job);
        } else if (digest != job->header.checkpoint_digest) {
            stop_move(job, FEE_V2_MOVE_FAILED);
        } else {
            job->comparing = false;
            job->stage = MOVE_GAP;
        }
        return;
    }
    const fee_v2_key_t *key = &job->cfg->keys[job->key];
    bool present = job->map[job->key].data_offset != FEE_V2_ABSENT_OFFSET;
    job->digest = fee_v2_set_crc_key(job->digest, key, present);
    if (!present) {
        ++job->key;
        return;
    }
    uint16_t index;
    if (!fee_v2_descriptor_encode(job->cfg, job->slot, key->key, job->data,
            key->length, job->phrase, &index) || index != job->key) {
        stop_move(job, FEE_V2_MOVE_FAILED);
        return;
    }
    job->record_crc = fee_v2_record_crc_begin(job->cfg, job->scan.fingerprint,
        &job->header.identity, job->slot, job->phrase);
    job->cursor = 0U;
    queue_phrase(job, job->slot, MOVE_DATA);
}

static void copy_data(fee_v2_move_t *job)
{
    const fee_v2_io_t *io = &job->io->observe;
    uint16_t length = job->cfg->keys[job->key].length;
    uint16_t count = length - job->cursor;
    if (count > 8U) {
        count = 8U;
    }
    uint16_t source = job->map[job->key].data_offset + job->cursor;
    memset(job->phrase, 0xff, 8U);
    if (!io->read(io->context, job->header.identity.parent, source, job->phrase, count)) {
        stop_move(job, FEE_V2_MOVE_FAILED);
        return;
    }
    job->record_crc = fee_v2_crc_update(job->record_crc, job->phrase, count);
    job->digest = fee_v2_crc_update(job->digest, job->phrase, count);
    job->cursor += count;
    uint8_t next = MOVE_DATA;
    if (job->cursor == length) {
        next = MOVE_COMMIT;
    }
    queue_phrase(job, job->data, next);
    job->data += 8U;
}

static void check_gap(fee_v2_move_t *job)
{
    const fee_v2_io_t *io = &job->io->observe;
    uint16_t end = job->slot + FEE_V2_INDEX_BYTES;
    if (job->data < end) {
        uint16_t count = FEE_V2_PAGE_BYTES - job->data % FEE_V2_PAGE_BYTES;
        if (count > end - job->data) {
            count = end - job->data;
        }
        if (io->probe(io->context, job->header.identity.zone, job->data, count) != FEE_V2_PROBE_BLANK) {
            stop_move(job, FEE_V2_MOVE_FAILED);
            return;
        }
        job->cursor = job->data + count;
        job->stage = MOVE_GAP_READ;
        return;
    }
    if (!fee_v2_encode_verified_header(job->cfg, job->scan.fingerprint, &job->header, job->encoded)) {
        stop_move(job, FEE_V2_MOVE_FAILED);
        return;
    }
    job->cursor = 48U;
    job->stage = MOVE_SUMMARY;
}

/* 判空证明可编程，独立读取确认间隙没有残留数据。 */
static void read_gap(fee_v2_move_t *job)
{
    const fee_v2_io_t *io = &job->io->observe;
    uint8_t bytes[32];
    uint16_t count = job->cursor - job->data;
    if (count > sizeof(bytes)) {
        count = sizeof(bytes);
    }
    if (!io->read(io->context, job->header.identity.zone, job->data, bytes, count)) {
        stop_move(job, FEE_V2_MOVE_FAILED);
        return;
    }
    for (uint16_t i = 0; i < count; ++i) {
        if (bytes[i] != 0xffU) {
            stop_move(job, FEE_V2_MOVE_FAILED);
            return;
        }
    }
    job->data += count;
    if (job->data == job->cursor) {
        job->stage = MOVE_GAP;
    }
}

static void mount_step(fee_v2_move_t *job)
{
    fee_v2_step_t step = fee_v2_job_step(&job->scan);
    if (step == FEE_V2_STEP_BUSY) {
        return;
    }
    if (step != FEE_V2_STEP_DONE) {
        stop_move(job, FEE_V2_MOVE_FAILED);
        return;
    }
    if (job->stage == MOVE_MOUNT) {
        if (!select_target(job)) {
            stop_move(job, FEE_V2_MOVE_FAILED);
            return;
        }
        job->stage = MOVE_PREPARE;
        return;
    }
    const fee_v2_identity_t *id = &job->header.identity;
    const fee_v2_mount_t *mount = &job->mount;
    if (mount->state != FEE_V2_MOUNT_RETIRE_PENDING || mount->current != id->zone ||
        mount->previous != id->parent || mount->retire != id->retire) {
        stop_move(job, FEE_V2_MOVE_UNKNOWN);
        return;
    }
    const fee_v2_header_t *actual = &mount->zones[id->zone].header;
    if (actual->identity.generation != id->generation ||
        actual->checkpoint_digest != job->header.checkpoint_digest ||
        actual->checkpoint_count != job->header.checkpoint_count) {
        stop_move(job, FEE_V2_MOVE_UNKNOWN);
        return;
    }
    job->status = FEE_V2_MOVE_RETIRE_PENDING;
}

fee_v2_move_status_t fee_v2_move_step(fee_v2_move_t *job)
{
    if (job == NULL) {
        return FEE_V2_MOVE_REJECTED;
    }
    if (job->status != FEE_V2_MOVE_BUSY) {
        return job->status;
    }
    switch (job->stage) {
    case MOVE_MOUNT:
    case MOVE_CONFIRM:
        mount_step(job);
        break;
    case MOVE_PREPARE:
    case MOVE_SUMMARY:
    case MOVE_SEAL:
        write_header(job);
        break;
    case MOVE_KEY:
        next_key(job);
        break;
    case MOVE_DATA:
        copy_data(job);
        break;
    case MOVE_COMMIT:
        fee_v2_record_commit_encode(job->record_crc, job->phrase);
        queue_phrase(job, job->slot + 8U, MOVE_KEY);
        if (!job->comparing) {
            ++job->header.checkpoint_count;
        }
        job->slot -= FEE_V2_INDEX_BYTES;
        ++job->key;
        break;
    case MOVE_GAP:
        check_gap(job);
        break;
    case MOVE_GAP_READ:
        read_gap(job);
        break;
    case MOVE_PROBE:
        probe_phrase(job);
        break;
    case MOVE_PROGRAM:
        program_phrase(job);
        break;
    case MOVE_READBACK:
        readback(job);
        break;
    case MOVE_REMOUNT:
        if (!fee_v2_mount_begin(&job->scan, job->cfg, &job->io->observe,
                job->map, job->cfg->key_count, &job->mount)) {
            stop_move(job, FEE_V2_MOVE_UNKNOWN);
            break;
        }
        job->stage = MOVE_CONFIRM;
        break;
    case MOVE_CLEAR:
        if (job->key < job->cfg->key_count) {
            job->map[job->key].slot_offset = FEE_V2_ABSENT_OFFSET;
            job->map[job->key].data_offset = FEE_V2_ABSENT_OFFSET;
            ++job->key;
        } else {
            job->status = job->terminal;
        }
        break;
    default:
        stop_move(job, FEE_V2_MOVE_FAILED);
        break;
    }
    return job->status;
}
