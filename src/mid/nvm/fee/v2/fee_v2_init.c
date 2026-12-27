/**
 * @file fee_v2_init.c
 * @brief 首次建区只写两代空区头，不擦除，不修补半写的区。
 * @details
 *   扫描三区 -> 全空 -> 写 A -> 重扫确认 A
 *                 仅 A 合格 -> 写 B -> 重扫确认 A、B 和空白 C
 *   每写完一区都必须看到预期进展，禁止回到前一区重试。
 * @date 2026-12-27
 */
#include "fee_v2_init.h"
#include <string.h>

enum {
    INIT_SCAN, INIT_DIGEST, INIT_PROBE, INIT_PROGRAM, INIT_VERIFY
};

bool fee_v2_init_begin(fee_v2_init_t *job, const fee_v2_config_t *cfg,
    const fee_v2_append_io_t *io, fee_v2_ref_t *map, size_t count)
{
    if (job == NULL || job->status == FEE_V2_INIT_BUSY) {
        return false;
    }
    memset(job, 0, sizeof(*job));
    job->status = FEE_V2_INIT_FAILED;
    if (io == NULL || io->program == NULL) {
        return false;
    }
    if (!fee_v2_mount_begin(&job->scan, cfg, &io->observe, map, count, &job->mount)) {
        return false;
    }
    job->cfg = cfg;
    job->io = io;
    job->map = map;
    job->zone = FEE_V2_ABSENT_ZONE;
    job->stage = INIT_SCAN;
    job->status = FEE_V2_INIT_BUSY;
    return true;
}

/* 扫描器已检查区号、父代规则、双端封口、集合摘要和间隙。 */
static bool empty_checkpoint(const fee_v2_scan_t *zone, uint64_t generation)
{
    if (zone->state != FEE_V2_ZONE_SEALED || zone->closed_tail) {
        return false;
    }
    if (zone->entries != 0U || zone->header.checkpoint_count != 0U) {
        return false;
    }
    return zone->header.identity.generation == generation;
}

static void select_target(fee_v2_init_t *job)
{
    const fee_v2_mount_t *mount = &job->mount;
    const fee_v2_scan_t *zones = mount->zones;
    job->status = FEE_V2_INIT_UNSAFE;
    if (zones[2].state != FEE_V2_ZONE_BLANK) {
        return;
    }
    if (mount->state == FEE_V2_MOUNT_VIRGIN) {
        if (job->zone != FEE_V2_ABSENT_ZONE) {
            return;
        }
        job->zone = 0U;
    } else if (mount->state == FEE_V2_MOUNT_HISTORICAL_ONLY) {
        if (job->zone == 1U || mount->historical != 0U) {
            return;
        }
        if (!empty_checkpoint(&zones[0], 1U) || zones[1].state != FEE_V2_ZONE_BLANK) {
            return;
        }
        job->zone = 1U;
    } else if (mount->state == FEE_V2_MOUNT_CURRENT) {
        if (job->zone == 0U || mount->current != 1U || mount->previous != 0U) {
            return;
        }
        if (empty_checkpoint(&zones[0], 1U) && empty_checkpoint(&zones[1], 2U)) {
            job->status = FEE_V2_INIT_READY;
        }
        return;
    } else {
        return;
    }
    job->status = FEE_V2_INIT_BUSY;
    job->key = 0U;
    job->index = 0U;
    job->digest = fee_v2_set_crc_begin(job->cfg, job->scan.fingerprint);
    job->stage = INIT_DIGEST;
}

static void prepare_header(fee_v2_init_t *job)
{
    /* 空集合也要把每个缺失键算入摘要，每步只算一个。 */
    if (job->key < job->cfg->key_count) {
        const fee_v2_key_t *key = &job->cfg->keys[job->key];
        job->digest = fee_v2_set_crc_key(job->digest, key, false);
        ++job->key;
        return;
    }

    fee_v2_header_t header = {0};
    header.identity.zone = job->zone;
    header.identity.generation = job->zone + 1U;
    header.identity.retire = FEE_V2_ABSENT_ZONE;
    header.identity.parent = FEE_V2_ABSENT_ZONE;
    if (job->zone == 1U) {
        header.identity.parent = 0U;
        header.identity.parent_generation = 1U;
    }
    header.checkpoint_digest = fee_v2_crc_finish(job->digest);
    if (!fee_v2_encode_verified_header(job->cfg, job->scan.fingerprint, &header, job->encoded)) {
        job->status = FEE_V2_INIT_FAILED;
        return;
    }
    job->stage = INIT_PROBE;
}

/* 每个值是区头内的字节偏移。加 64 表示尾端镜像。
 * 首端准备 -> 尾端准备 -> 两端集合信息 -> 两端封口。 */
static const uint8_t order[] = {
    0U, 8U, 16U, 24U, 32U, 40U,
    64U, 72U, 80U, 88U, 96U, 104U,
    48U, 112U, 56U, 120U
};

static void write_step(fee_v2_init_t *job)
{
    const fee_v2_io_t *io = &job->io->observe;
    uint8_t pos = order[job->index];
    uint16_t base = 0U;
    if (pos >= FEE_V2_HEADER_BYTES) {
        pos -= FEE_V2_HEADER_BYTES;
        base = job->cfg->zone_bytes - FEE_V2_HEADER_BYTES;
    }
    const uint8_t *phrase = &job->encoded[pos];
    if (job->stage == INIT_PROBE) {
        job->offset = base + pos;
        if (io->probe(io->context, job->zone, job->offset, 8U) != FEE_V2_PROBE_BLANK) {
            job->status = FEE_V2_INIT_UNSAFE;
            return;
        }
        job->stage = INIT_PROGRAM;
        return;
    }
    if (job->stage == INIT_PROGRAM) {
        fee_v2_program_result_t result = job->io->program(io->context, job->zone, job->offset, phrase);
        if (result == FEE_V2_PROGRAM_OK) {
            job->stage = INIT_VERIFY;
        } else if (result == FEE_V2_PROGRAM_FAILED || result == FEE_V2_PROGRAM_REJECTED) {
            job->status = FEE_V2_INIT_FAILED;
        } else {
            job->status = FEE_V2_INIT_UNKNOWN;
        }
        return;
    }

    uint8_t bytes[FEE_V2_PHRASE_BYTES];
    if (!io->read(io->context, job->zone, job->offset, bytes, sizeof(bytes)) ||
            memcmp(bytes, phrase, sizeof(bytes)) != 0) {
        job->status = FEE_V2_INIT_UNKNOWN;
        return;
    }
    ++job->index;
    if (job->index < sizeof(order)) {
        job->stage = INIT_PROBE;
        return;
    }
    if (!fee_v2_mount_begin(&job->scan, job->cfg, io, job->map, job->cfg->key_count, &job->mount)) {
        job->status = FEE_V2_INIT_FAILED;
        return;
    }
    job->stage = INIT_SCAN;
}

fee_v2_init_status_t fee_v2_init_step(fee_v2_init_t *job, bool authorized)
{
    if (job == NULL) {
        return FEE_V2_INIT_FAILED;
    }
    if (job->status != FEE_V2_INIT_BUSY) {
        return job->status;
    }
    if (!authorized) {
        job->status = FEE_V2_INIT_DENIED;
        return job->status;
    }
    switch (job->stage) {
    case INIT_SCAN: {
        fee_v2_step_t result = fee_v2_job_step(&job->scan);
        if (result == FEE_V2_STEP_DONE) {
            select_target(job);
        } else if (result != FEE_V2_STEP_BUSY) {
            job->status = FEE_V2_INIT_FAILED;
        }
        break;
    }
    case INIT_DIGEST:
        prepare_header(job);
        break;
    case INIT_PROBE:
    case INIT_PROGRAM:
    case INIT_VERIFY:
        write_step(job);
        break;
    default:
        job->status = FEE_V2_INIT_FAILED;
        break;
    }
    return job->status;
}

bool fee_v2_init_cancel(fee_v2_init_t *job)
{
    if (job == NULL || job->status != FEE_V2_INIT_BUSY) {
        return false;
    }
    job->status = FEE_V2_INIT_CANCELLED;
    return true;
}
