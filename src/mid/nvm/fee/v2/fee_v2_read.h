/**
 * @file fee_v2_read.h
 * @brief Read one whole record under a stable, completed V2 mount.
 * @details Caller owns the mount, index and staging area. No Flash mutation.
 * @author OpenAI Codex
 * @date 2026-12-27
 */
#ifndef FEE_V2_READ_H
#define FEE_V2_READ_H

#include "fee_v2_format.h"

typedef enum {
    FEE_V2_READ_INVALID = 0, /* 非法参数、未配置的键、缓冲不足 */
    FEE_V2_READ_UNAVAILABLE, /* 没有可信的当前区，不能据此判定键缺失 */
    FEE_V2_READ_MISSING,     /* 已配置且确认当前区没有这条记录 */
    FEE_V2_READ_BUSY,
    FEE_V2_READ_IO_ERROR,
    FEE_V2_READ_CORRUPT,
    FEE_V2_READ_CANCELLED,
    FEE_V2_READ_OK
} fee_v2_read_status_t;

typedef struct {
    const fee_v2_job_t *mount;
    uint8_t *scratch;
    uint32_t crc;
    uint16_t key_index;
    uint16_t length;
    uint16_t cursor;
    uint8_t stage;
    fee_v2_read_status_t status;
    uint8_t commit[FEE_V2_PHRASE_BYTES];
} fee_v2_read_t;

/**
 * @brief Begin a lookup with no media access. Only BUSY needs stepping.
 * @param[in,out] job Zero before first use. Busy reentry returns INVALID without changing the job.
 * @param[in] mount Completed fee_v2_mount_begin job under uninterrupted exclusive ownership.
 * @param[in] key Physical FEE key, not a block offset.
 * @param[out] scratch Private staging bytes, disjoint from job, mount, map and published data.
 * @param[in] capacity Available scratch bytes. Never inspect scratch before READ_OK.
 * @note Reuse the mount only while its map, configuration and medium remain unchanged.
 *       Discard it before mutation, on controller uncertainty or after integrity or I/O errors.
 */
fee_v2_read_status_t fee_v2_read_begin(fee_v2_read_t *job, const fee_v2_job_t *mount,
    uint16_t key, uint8_t *scratch, size_t capacity);

/** @brief At most one read per step. Terminal calls perform no I/O. */
fee_v2_read_status_t fee_v2_read_step(fee_v2_read_t *job);

/** @brief Cancel a pending read. The staging area remains unpublished. */
bool fee_v2_read_cancel(fee_v2_read_t *job);

/** @brief Borrow verified bytes until scratch reuse. Failure returns NULL and zero length. */
const uint8_t *fee_v2_read_value(const fee_v2_read_t *job, uint16_t *length);

#endif
