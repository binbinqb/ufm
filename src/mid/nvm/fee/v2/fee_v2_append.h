/**
 * @file    fee_v2_append.h
 * @brief   Private incremental FEE V2 single-record append transaction.
 * @details Candidate only; no GC, erase, production registration or RTOS dependency.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
#ifndef FEE_V2_APPEND_H
#define FEE_V2_APPEND_H

#include "fee_v2_format.h"

typedef enum {
    FEE_V2_PROGRAM_OK = 0,    /**< @brief Command completed; independent readback required. */
    FEE_V2_PROGRAM_REJECTED,  /**< @brief No command launched; media unchanged by this call. */
    FEE_V2_PROGRAM_FAILED,    /**< @brief Definite command failure; media may have changed. */
    FEE_V2_PROGRAM_UNKNOWN    /**< @brief Launched outcome not known; never reissue here. */
} fee_v2_program_result_t;

typedef struct {
    fee_v2_io_t observe;
    /** @brief Program one already-probed, aligned 8 B phrase through observe.context. */
    fee_v2_program_result_t (*program)(void *context, uint8_t zone, uint16_t offset,
        const uint8_t phrase[FEE_V2_PHRASE_BYTES]);
} fee_v2_append_io_t;

typedef enum {
    FEE_V2_APPEND_BUSY = 0,
    FEE_V2_APPEND_SUCCESS,
    FEE_V2_APPEND_REJECTED,
    FEE_V2_APPEND_FAILED,
    FEE_V2_APPEND_UNKNOWN,
    FEE_V2_APPEND_CANCELLED
} fee_v2_append_status_t;

typedef struct {
    fee_v2_append_status_t status;
    bool program_attempted;
    bool media_may_have_changed;
    bool commit_attempted;
    fee_v2_program_result_t last_program; /**< @brief Meaningful only if program_attempted. */
    fee_v2_mount_t mount; /**< @brief Current refs and roles valid only on SUCCESS. */
} fee_v2_append_result_t;

/**
 * @brief Caller-owned private append state and bounded scratch.
 * @details All member fields are private to the job; do not modify while BUSY.
 *          The embedded mount job uses the same caller map, never another map.
 */
typedef struct {
    fee_v2_job_t mount_job;
    fee_v2_mount_t mounted;
    const fee_v2_config_t *cfg;
    const fee_v2_append_io_t *io;
    fee_v2_ref_t *map;
    const uint8_t *payload;
    fee_v2_append_result_t *result;
    fee_v2_append_status_t status;
    fee_v2_append_status_t terminal;
    fee_v2_program_result_t last_program;
    uint32_t record_crc;
    uint16_t map_count;
    uint16_t clear_cursor;
    uint16_t key;
    uint16_t key_index;
    uint16_t length;
    uint16_t aligned_length;
    uint16_t cursor;
    uint16_t data_offset;
    uint16_t slot;
    uint8_t zone;
    uint8_t stage;
    bool program_attempted;
    bool media_may_have_changed;
    bool commit_attempted;
    bool commit_may_have_launched;
    bool cancel_requested;
    uint8_t phrase[FEE_V2_PHRASE_BYTES];
    uint8_t index[FEE_V2_INDEX_BYTES];
} fee_v2_append_job_t;

/**
 * @brief Begin one append by scheduling a fresh read-only mount, without I/O.
 * @param[out] job Zero-initialized new or previously terminal caller-owned job.
 * @param[in] cfg Stable configuration; validated incrementally by the mount.
 * @param[in] io Checked observe and program callbacks.
 * @param[out] map Exactly cfg->key_count refs; scratch invalid until SUCCESS.
 * @param[in] key Configured physical key.
 * @param[in] payload Immutable logical bytes, alive until terminal.
 * @param[in] length Logical payload length, excluding padding.
 * @param[out] result Separate output invalidated at entry; flags published on terminal.
 * @return False if start arguments are invalid or the same job is already BUSY.
 *         Rejected idle begin invalidates supplied result but does not clear an arbitrary map.
 *         Busy reentry is inert. An accepted job clears its map before any non-success terminal.
 * @note All buffers, config and medium are disjoint and remain exclusively owned
 *       until terminal. Previous read authority ends at begin/ownership release.
 */
bool fee_v2_append_begin(fee_v2_append_job_t *job, const fee_v2_config_t *cfg,
    const fee_v2_append_io_t *io, fee_v2_ref_t *map, size_t map_count, uint16_t key,
    const uint8_t *payload, uint16_t length, fee_v2_append_result_t *result);

/**
 * @brief Advance one bounded unit, at most one media callback per step.
 * @details Fresh mount follows its page-local bounds; each append I/O is one 8 B phrase.
 * @return Terminal states stay unchanged; no further callbacks occur.
 */
fee_v2_append_status_t fee_v2_append_step(fee_v2_append_job_t *job);

/**
 * @brief Request cancellation; subsequent steps clear the work map before terminal.
 * @note Potentially issued commit without confirmation produces UNKNOWN.
 *       Repeated accepted cancellation is idempotent; a prior error cleanup is not overridden.
 */
bool fee_v2_append_cancel(fee_v2_append_job_t *job);

#endif
