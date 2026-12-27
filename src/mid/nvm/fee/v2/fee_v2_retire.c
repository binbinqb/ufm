/**
 * @file fee_v2_retire.c
 * @brief Revalidate both generations, retire once, then remount.
 * @details 只接受一页一区。一次发令后不重试，不保存跨任务许可。
 * @par Status
 * Experimental, FEE03c-2c.
 * @author OpenAI Codex
 * @date 2026-12-27
 */
#include "fee_v2_retire.h"
#include <string.h>

/*
 * 重新挂载 -> 核对最新检查点 -> 发令一次 -> 等待完成 -> 再挂载 -> CURRENT
 *      A 老区，B 父区，C 新区                 A 必须全空，C、B 仍须匹配
 * 任一异常 -> 清空工作索引。控制器结果未知时只清 RAM，不再访问介质。
 */
enum {
    RETIRE_CHECK, RETIRE_START, RETIRE_WAIT, RETIRE_REMOUNT, RETIRE_CONFIRM, RETIRE_CLEAR
};

bool fee_v2_retire_begin(fee_v2_retire_t *job, const fee_v2_config_t *cfg,
    const fee_v2_retire_io_t *io, fee_v2_ref_t *map, size_t count, const fee_v2_header_t *expected)
{
    if (job == NULL || job->status == FEE_V2_RETIRE_BUSY) {
        return false;
    }
    job->status = FEE_V2_RETIRE_REJECTED;
    if (cfg == NULL || cfg->zone_bytes != FEE_V2_PAGE_BYTES || expected == NULL) {
        return false;
    }
    if (io == NULL || io->start == NULL || io->poll == NULL || io->timeout_ms == 0U) {
        return false;
    }
    /* 先复制请求，避免复用作业区时把原挂载结果清掉。 */
    fee_v2_header_t request = *expected;
    memset(job, 0, sizeof(*job));
    if (!fee_v2_mount_begin(&job->scan, cfg, &io->observe, map, count, &job->mount)) {
        return false;
    }
    job->expected = request;
    job->cfg = cfg;
    job->io = io;
    job->map = map;
    job->stage = RETIRE_CHECK;
    job->status = FEE_V2_RETIRE_BUSY;
    return true;
}

static void stop_retire(fee_v2_retire_t *job, fee_v2_retire_status_t reason)
{
    job->terminal = reason;
    job->stage = RETIRE_CLEAR;
}

bool fee_v2_retire_cancel(fee_v2_retire_t *job)
{
    if (job == NULL || job->status != FEE_V2_RETIRE_BUSY) {
        return false;
    }
    if (job->stage != RETIRE_CHECK && job->stage != RETIRE_START) {
        return false;
    }
    stop_retire(job, FEE_V2_RETIRE_CANCELLED);
    return true;
}

static bool same_checkpoint(const fee_v2_retire_t *job)
{
    const fee_v2_mount_t *mount = &job->mount;
    const fee_v2_identity_t *expected = &job->expected.identity;
    if (mount->current >= FEE_V2_ZONE_COUNT || expected->retire >= FEE_V2_ZONE_COUNT) {
        return false;
    }
    if (mount->current != expected->zone || mount->previous != expected->parent) {
        return false;
    }
    const fee_v2_scan_t *current = &mount->zones[mount->current];
    const fee_v2_identity_t *actual = &current->header.identity;
    if (current->closed_tail || current->entries != job->expected.checkpoint_count) {
        return false;
    }
    if (current->header.checkpoint_count != job->expected.checkpoint_count ||
        current->header.checkpoint_digest != job->expected.checkpoint_digest) {
        return false;
    }
    if (actual->generation != expected->generation || actual->parent_generation != expected->parent_generation) {
        return false;
    }
    return actual->retire == expected->retire && actual->retire_generation == expected->retire_generation;
}

static void check_mount(fee_v2_retire_t *job)
{
    fee_v2_step_t step = fee_v2_job_step(&job->scan);
    if (step == FEE_V2_STEP_BUSY) {
        return;
    }
    const fee_v2_mount_t *mount = &job->mount;
    uint8_t target = job->expected.identity.retire;
    if (job->stage == RETIRE_CHECK) {
        /* 只有三代完整且两轮内容比较通过，扫描器才返回待回收。 */
        if (step != FEE_V2_STEP_DONE || mount->state != FEE_V2_MOUNT_RETIRE_PENDING ||
            mount->retire != target || !same_checkpoint(job)) {
            stop_retire(job, FEE_V2_RETIRE_REJECTED);
            return;
        }
        job->stage = RETIRE_START;
        return;
    }

    /* 扫描器同时检查物理判空和整页回读。仅凭控制器 DONE 不能恢复写入。 */
    if (step != FEE_V2_STEP_DONE || mount->state != FEE_V2_MOUNT_CURRENT ||
        !same_checkpoint(job) || mount->zones[target].state != FEE_V2_ZONE_BLANK) {
        stop_retire(job, FEE_V2_RETIRE_FAILED);
        return;
    }
    job->status = FEE_V2_RETIRE_CURRENT;
}

static void erase_reply(fee_v2_retire_t *job, fee_v2_erase_result_t reply)
{
    switch (reply) {
    case FEE_V2_ERASE_PENDING:
        job->stage = RETIRE_WAIT;
        break;
    case FEE_V2_ERASE_DONE:
        job->stage = RETIRE_REMOUNT;
        break;
    case FEE_V2_ERASE_FAILED:
        stop_retire(job, FEE_V2_RETIRE_FAILED);
        break;
    default:
        /* 轮询时已发过命令，不能接受“未发令”的回答。 */
        stop_retire(job, FEE_V2_RETIRE_UNKNOWN);
        break;
    }
}

static void start_erase(fee_v2_retire_t *job, uint32_t now_ms)
{
    uint8_t target = job->mount.retire;
    if (target >= FEE_V2_ZONE_COUNT || target != job->expected.identity.retire) {
        stop_retire(job, FEE_V2_RETIRE_REJECTED);
        return;
    }
    uint32_t offset = job->cfg->zone_offsets[target];
    job->stage = RETIRE_WAIT;
    job->started_ms = now_ms;
    fee_v2_erase_result_t reply = job->io->start(job->io->observe.context, offset);
    if (reply == FEE_V2_ERASE_REJECTED) {
        stop_retire(job, FEE_V2_RETIRE_REJECTED);
        return;
    }
    erase_reply(job, reply);
}

fee_v2_retire_status_t fee_v2_retire_step(fee_v2_retire_t *job, uint32_t now_ms)
{
    if (job == NULL) {
        return FEE_V2_RETIRE_REJECTED;
    }
    if (job->status != FEE_V2_RETIRE_BUSY) {
        return job->status;
    }
    switch (job->stage) {
    case RETIRE_CHECK:
    case RETIRE_CONFIRM:
        check_mount(job);
        break;
    case RETIRE_START:
        start_erase(job, now_ms);
        break;
    case RETIRE_WAIT:
        if (now_ms - job->started_ms >= job->io->timeout_ms) {
            stop_retire(job, FEE_V2_RETIRE_UNKNOWN);
        } else {
            erase_reply(job, job->io->poll(job->io->observe.context));
        }
        break;
    case RETIRE_REMOUNT:
        if (!fee_v2_mount_begin(&job->scan, job->cfg, &job->io->observe,
                job->map, job->cfg->key_count, &job->mount)) {
            stop_retire(job, FEE_V2_RETIRE_FAILED);
            break;
        }
        job->stage = RETIRE_CONFIRM;
        break;
    case RETIRE_CLEAR:
        if (job->clear_index < job->cfg->key_count) {
            fee_v2_ref_t *ref = &job->map[job->clear_index++];
            ref->data_offset = FEE_V2_ABSENT_OFFSET;
            ref->slot_offset = FEE_V2_ABSENT_OFFSET;
        } else {
            job->status = job->terminal;
        }
        break;
    default:
        stop_retire(job, FEE_V2_RETIRE_UNKNOWN);
        break;
    }
    return job->status;
}
