/**
 * @file fee_v2_retire.h
 * @brief Private single-page retirement after checkpoint migration.
 * @details Caller owns the job, index and exclusive controller access.
 * @par Status
 * Experimental, FEE03c-2c.
 * @author OpenAI Codex
 * @date 2026-12-27
 */
#ifndef FEE_V2_RETIRE_H
#define FEE_V2_RETIRE_H

#include "fee_v2_format.h"

typedef enum {
    FEE_V2_ERASE_UNKNOWN = 0,
    FEE_V2_ERASE_REJECTED, /* 仅 start 可用，明确未发令 */
    FEE_V2_ERASE_PENDING,
    FEE_V2_ERASE_DONE,
    FEE_V2_ERASE_FAILED   /* 已停止，介质可能改变 */
} fee_v2_erase_result_t;

typedef struct {
    fee_v2_io_t observe;
    /* 相对窗口的字节偏移。只擦一页，底层同步检查地址及控制器准入。 */
    fee_v2_erase_result_t (*start)(void *context, uint32_t page_offset);
    fee_v2_erase_result_t (*poll)(void *context);
    uint32_t timeout_ms;
} fee_v2_retire_io_t;

typedef enum {
    FEE_V2_RETIRE_REJECTED = 0,
    FEE_V2_RETIRE_BUSY,
    FEE_V2_RETIRE_CANCELLED,
    FEE_V2_RETIRE_FAILED,
    FEE_V2_RETIRE_UNKNOWN,
    FEE_V2_RETIRE_CURRENT
} fee_v2_retire_status_t;

/** @brief Zero before first use. Only CURRENT publishes mount and map. */
typedef struct {
    fee_v2_job_t scan;
    fee_v2_mount_t mount;
    fee_v2_header_t expected;
    const fee_v2_config_t *cfg;
    const fee_v2_retire_io_t *io;
    fee_v2_ref_t *map;
    uint32_t started_ms;
    uint16_t clear_index;
    uint8_t stage;
    fee_v2_retire_status_t status;
    fee_v2_retire_status_t terminal;
} fee_v2_retire_t;

/** @brief Supply the expected newest header from a verified RETIRE_PENDING mount.
 *  @param[in,out] job Zeroed or terminal job, unchanged on busy reentry.
 *  @param[in] cfg Validated on mount, one 1024-byte page per zone.
 *  @param[in] io Non-reentrant controller callbacks and nonzero timeout in ms.
 *  @param[out] map Exclusive scratch, usable only after CURRENT.
 *  @param[in] count Exactly one entry per configured key.
 *  @param[in] expected Newest checkpoint identity and digest, copied on entry.
 *  @return True when accepted. A rejected call grants no access to the map.
 *  @note Hold stable exclusive ownership and immutable configuration through terminal.
 *        The supplied identity selects a transaction and never grants erase rights.
 */
bool fee_v2_retire_begin(fee_v2_retire_t *job, const fee_v2_config_t *cfg,
    const fee_v2_retire_io_t *io, fee_v2_ref_t *map, size_t count, const fee_v2_header_t *expected);

/** @brief One callback at most. Pass a monotonic wrapping millisecond counter.
 *  @note UNKNOWN requires controller qualification before any further media access.
 */
fee_v2_retire_status_t fee_v2_retire_step(fee_v2_retire_t *job, uint32_t now_ms);

/** @brief Only accepted before launch. Continue stepping even when cancellation is refused. */
bool fee_v2_retire_cancel(fee_v2_retire_t *job);

#endif
