/**
 * @file fee_v2_read.c
 * @brief Check the indexed record again before publishing its logical bytes.
 * @author OpenAI Codex
 * @date 2026-12-27
 */
#include "fee_v2_read.h"
#include <string.h>

/*
 * 已完成的三区挂载 -> 查键 -> 读描述符及提交字 -> 分段读载荷 -> 检查填充 -> 发布
 *                              任何不一致都停止，不能再去旧区找一个值顶替。
 */
enum { READ_INDEX, READ_DATA, READ_PADDING };

static bool readable(const fee_v2_job_t *mount)
{
    if (mount == NULL || mount->status != FEE_V2_STEP_DONE || mount->mount_out == NULL) {
        return false;
    }
    const fee_v2_mount_t *roles = &mount->working_mount;
    if (roles->current >= FEE_V2_ZONE_COUNT) {
        return false;
    }
    if (roles->zones[roles->current].state != FEE_V2_ZONE_SEALED) {
        return false;
    }
    /* 封尾只禁止追加。迁移中的当前区仍可读取已验证的记录。 */
    switch (roles->state) {
    case FEE_V2_MOUNT_CURRENT:
    case FEE_V2_MOUNT_RETIRE_PENDING:
    case FEE_V2_MOUNT_PRECOMMIT_PENDING:
        return true;
    default:
        return false;
    }
}

fee_v2_read_status_t fee_v2_read_begin(fee_v2_read_t *job, const fee_v2_job_t *mount,
    uint16_t key, uint8_t *scratch, size_t capacity)
{
    if (job == NULL || job->status == FEE_V2_READ_BUSY) {
        return FEE_V2_READ_INVALID;
    }
    memset(job, 0, sizeof(*job));
    if (scratch == NULL || mount == NULL) {
        return FEE_V2_READ_INVALID;
    }
    if (!readable(mount)) {
        job->status = FEE_V2_READ_UNAVAILABLE;
        return job->status;
    }
    if (!fee_v2_find_key(mount->cfg, key, &job->key_index)) {
        return FEE_V2_READ_INVALID;
    }
    job->length = mount->cfg->keys[job->key_index].length;
    if (capacity < job->length) {
        return FEE_V2_READ_INVALID;
    }
    const fee_v2_ref_t *ref = &mount->map[job->key_index];
    if (ref->slot_offset == FEE_V2_ABSENT_OFFSET && ref->data_offset == FEE_V2_ABSENT_OFFSET) {
        job->status = FEE_V2_READ_MISSING;
        return job->status;
    }
    job->mount = mount;
    job->scratch = scratch;
    job->stage = READ_INDEX;
    job->status = FEE_V2_READ_BUSY;
    return job->status;
}

static void read_index(fee_v2_read_t *job)
{
    const fee_v2_job_t *mount = job->mount;
    const fee_v2_ref_t *ref = &mount->map[job->key_index];
    const uint8_t zone = mount->working_mount.current;
    const fee_v2_scan_t *scan = &mount->working_mount.zones[zone];
    const uint32_t end = mount->cfg->zone_bytes - FEE_V2_HEADER_BYTES;
    const uint32_t first = end - (uint32_t)scan->entries * FEE_V2_INDEX_BYTES;
    uint16_t slot = ref->slot_offset;
    if (slot < first || slot >= end || slot % FEE_V2_INDEX_BYTES != 0U) {
        job->status = FEE_V2_READ_CORRUPT;
        return;
    }
    uint8_t index[FEE_V2_INDEX_BYTES];
    if (!mount->io->read(mount->io->context, zone, slot, index, sizeof(index))) {
        job->status = FEE_V2_READ_IO_ERROR;
        return;
    }
    uint16_t found;
    uint16_t offset;
    if (!fee_v2_descriptor_decode(mount->cfg, slot, index, &found, &offset)) {
        job->status = FEE_V2_READ_CORRUPT;
        return;
    }
    if (found != job->key_index || offset != ref->data_offset || (uint32_t)offset + job->length > scan->data_end) {
        job->status = FEE_V2_READ_CORRUPT;
        return;
    }
    job->crc = fee_v2_record_crc_begin(mount->cfg, mount->fingerprint, &scan->header.identity, slot, index);
    memcpy(job->commit, index + FEE_V2_PHRASE_BYTES, sizeof(job->commit));
    job->stage = READ_DATA;
}

static void read_data(fee_v2_read_t *job)
{
    const fee_v2_job_t *mount = job->mount;
    uint16_t offset = mount->map[job->key_index].data_offset + job->cursor;
    uint16_t count = job->length - job->cursor;
    uint16_t page_left = FEE_V2_PAGE_BYTES - offset % FEE_V2_PAGE_BYTES;
    if (count > 64U) {
        count = 64U;
    }
    if (count > page_left) {
        count = page_left;
    }
    /* 直接写入 NVM 私有临时区，公开的 RAM 镜像不参与分段读取。 */
    uint8_t *dst = job->scratch + job->cursor;
    if (!mount->io->read(mount->io->context, mount->working_mount.current, offset, dst, count)) {
        job->status = FEE_V2_READ_IO_ERROR;
        return;
    }
    job->crc = fee_v2_crc_update(job->crc, dst, count);
    job->cursor += count;
    if (job->cursor != job->length) {
        return;
    }
    if (!fee_v2_record_crc_matches(job->commit, job->crc)) {
        job->status = FEE_V2_READ_CORRUPT;
    } else if (job->length % FEE_V2_PHRASE_BYTES != 0U) {
        job->stage = READ_PADDING;
    } else {
        job->status = FEE_V2_READ_OK;
    }
}

static void read_padding(fee_v2_read_t *job)
{
    const fee_v2_job_t *mount = job->mount;
    uint16_t offset = mount->map[job->key_index].data_offset + job->length;
    uint16_t count = FEE_V2_PHRASE_BYTES - job->length % FEE_V2_PHRASE_BYTES;
    uint8_t padding[FEE_V2_PHRASE_BYTES];
    if (!mount->io->read(mount->io->context, mount->working_mount.current, offset, padding, count)) {
        job->status = FEE_V2_READ_IO_ERROR;
        return;
    }
    for (uint16_t i = 0; i < count; ++i) {
        if (padding[i] != 0xffU) {
            job->status = FEE_V2_READ_CORRUPT;
            return;
        }
    }
    job->status = FEE_V2_READ_OK;
}

fee_v2_read_status_t fee_v2_read_step(fee_v2_read_t *job)
{
    if (job == NULL) {
        return FEE_V2_READ_INVALID;
    }
    if (job->status != FEE_V2_READ_BUSY) {
        return job->status;
    }
    switch (job->stage) {
    case READ_INDEX:
        read_index(job);
        break;
    case READ_DATA:
        read_data(job);
        break;
    case READ_PADDING:
        read_padding(job);
        break;
    default:
        job->status = FEE_V2_READ_INVALID;
        break;
    }
    return job->status;
}

bool fee_v2_read_cancel(fee_v2_read_t *job)
{
    if (job == NULL || job->status != FEE_V2_READ_BUSY) {
        return false;
    }
    job->status = FEE_V2_READ_CANCELLED;
    return true;
}

const uint8_t *fee_v2_read_value(const fee_v2_read_t *job, uint16_t *length)
{
    if (length == NULL) {
        return NULL;
    }
    *length = 0U;
    if (job == NULL || job->status != FEE_V2_READ_OK) {
        return NULL;
    }
    *length = job->length;
    return job->scratch;
}
