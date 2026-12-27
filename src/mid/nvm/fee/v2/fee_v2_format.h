/**
 * @file    fee_v2_format.h
 * @brief   Private FEE V2 byte format and read-only recovery interface.
 * @details Format candidate only; no V1 linkage or physical command submission.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
#ifndef FEE_V2_FORMAT_H
#define FEE_V2_FORMAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FEE_V2_ZONE_COUNT     (3U)       /**< @brief Current/previous/migration regions. */
#define FEE_V2_PAGE_BYTES     (1024U)    /**< @brief Physical erase unit. */
#define FEE_V2_WINDOW_BYTES   (131072UL) /**< @brief Existing physical access window. */
#define FEE_V2_HEADER_BYTES   (64U)      /**< @brief Size of each mirrored header. */
#define FEE_V2_INDEX_BYTES    (16U)      /**< @brief Fixed descriptor and commit slot. */
#define FEE_V2_PHRASE_BYTES   (8U)       /**< @brief Physical program alignment. */
#define FEE_V2_GAP_BYTES      (32U)      /**< @brief Minimum data-to-next-slot distance. */
#define FEE_V2_ABSENT_ZONE    (0xffU)    /**< @brief No zone identity. */
#define FEE_V2_ABSENT_OFFSET  (0xffffU)  /**< @brief No valid record reference. */

typedef struct {
    uint16_t key;
    uint16_t length;
} fee_v2_key_t;

typedef struct {
    uint32_t layout_id;
    uint32_t zone_offsets[FEE_V2_ZONE_COUNT]; /**< @brief Relative to the physical window. */
    uint16_t zone_bytes;
    uint16_t key_count;
    const fee_v2_key_t *keys; /**< @brief Strictly increasing physical key IDs. */
} fee_v2_config_t;

typedef struct {
    uint8_t zone;
    uint8_t parent;
    uint8_t retire;
    uint64_t generation;
    uint64_t parent_generation;
    uint64_t retire_generation;
} fee_v2_identity_t;

typedef struct {
    fee_v2_identity_t identity;
    uint16_t checkpoint_count;
    uint32_t checkpoint_digest;
} fee_v2_header_t;

typedef struct {
    uint16_t data_offset;
    uint16_t slot_offset;
} fee_v2_ref_t;

typedef enum {
    FEE_V2_HEADER_INVALID = 0,
    FEE_V2_HEADER_PREPARED, /**< @brief Byte pattern only; blank seal needs physical proof. */
    FEE_V2_HEADER_SEALED
} fee_v2_header_state_t;

typedef enum {
    FEE_V2_PROBE_UNKNOWN = 0,
    FEE_V2_PROBE_BLANK,
    FEE_V2_PROBE_OCCUPIED
} fee_v2_probe_t;

/**
 * @brief Read-only media binding. The caller owns a stable view for the entire scan.
 * @details Read returns true only after the entire buffer is trustworthy.
 *          Probe is physical blank evidence, not a test of returned byte values.
 *          Zone IDs resolve to the validated configuration offsets and size.
 *          Recovery-job callbacks are positive-length and page-local.
 */
typedef struct {
    void *context;
    bool (*read)(void *context, uint8_t zone, uint16_t offset, uint8_t *dst, uint16_t length);
    fee_v2_probe_t (*probe)(void *context, uint8_t zone, uint16_t offset, uint16_t length);
} fee_v2_io_t;

typedef enum {
    FEE_V2_ZONE_UNKNOWN = 0,
    FEE_V2_ZONE_BLANK,
    FEE_V2_ZONE_PREPARED,
    FEE_V2_ZONE_SEALED
} fee_v2_zone_state_t;

typedef struct {
    fee_v2_zone_state_t state;
    fee_v2_header_t header;
    uint16_t entries;
    uint16_t data_end;
    bool closed_tail;
} fee_v2_scan_t;

typedef enum {
    FEE_V2_MOUNT_INVALID_CONFIG = 0,
    FEE_V2_MOUNT_UNKNOWN,
    FEE_V2_MOUNT_VIRGIN,
    FEE_V2_MOUNT_INCOMPLETE,
    FEE_V2_MOUNT_HISTORICAL_ONLY,
    FEE_V2_MOUNT_CURRENT,
    FEE_V2_MOUNT_RETIRE_PENDING,
    FEE_V2_MOUNT_PRECOMMIT_PENDING
} fee_v2_mount_state_t;

typedef struct {
    fee_v2_mount_state_t state;
    uint8_t current;
    uint8_t previous;
    uint8_t historical;
    uint8_t retire;
    fee_v2_scan_t zones[FEE_V2_ZONE_COUNT];
} fee_v2_mount_t;

/** @brief CRC-32/ISO-HDLC over length readable bytes; data may be NULL only for length zero. */
uint32_t fee_v2_crc32(const uint8_t *data, size_t length);

/** @brief Validate geometry, sorted key table and capacity; fingerprint is unchanged on failure. */
bool fee_v2_config_validate(const fee_v2_config_t *cfg, uint32_t *fingerprint);

/**
 * @brief Compute SET2 digest for values in configured key order.
 * @param[in] values Array of cfg->key_count pointers in configured order.
 *                   NULL element means absent; otherwise points to cfg key length readable bytes.
 * @param[out] digest Result on success.
 */
bool fee_v2_checkpoint_digest(const fee_v2_config_t *cfg, const uint8_t *const *values, uint32_t *digest);

/** @brief Serialize one complete header into a separate RAM buffer, unchanged on failure. */
bool fee_v2_encode_header(const fee_v2_config_t *cfg, const fee_v2_header_t *header, uint8_t out[FEE_V2_HEADER_BYTES]);

/** @brief Only after mounting the same immutable configuration. */
bool fee_v2_encode_verified_header(const fee_v2_config_t *cfg, uint32_t fingerprint,
    const fee_v2_header_t *header, uint8_t out[FEE_V2_HEADER_BYTES]);

/** @brief Decode one header into separate storage, unchanged on INVALID; physical blank proof is separate. */
fee_v2_header_state_t fee_v2_decode_header(const fee_v2_config_t *cfg, uint8_t zone,
    const uint8_t bytes[FEE_V2_HEADER_BYTES], fee_v2_header_t *header);

/** @brief Encode descriptor and commit into a separate RAM buffer, unchanged on failure. */
bool fee_v2_encode_record(const fee_v2_config_t *cfg, const fee_v2_identity_t *identity,
    uint16_t slot, uint16_t key, uint16_t offset, const uint8_t *payload,
    uint16_t length, uint8_t out[FEE_V2_INDEX_BYTES]);

/**
 * @brief Independently scan a zone without issuing any mutation.
 * @param[out] map Caller-owned array of at least cfg->key_count entries; cleared on entry and failure.
 *                 Offsets are valid only for SEALED.
 * @param[out] result Separate observation storage; no claim this individual zone is newest.
 * @note Configuration, backing media, output map and result do not overlap.
 * @return False for invalid API/configuration inputs; true when classified, including UNKNOWN.
 */
bool fee_v2_scan_zone(const fee_v2_config_t *cfg, const fee_v2_io_t *io, uint8_t zone,
    fee_v2_ref_t *map, size_t map_count, fee_v2_scan_t *result);

/**
 * @brief Reconstruct role evidence from all three stable zones.
 * @param[out] map Caller-owned array of at least cfg->key_count entries, cleared on entry/failure.
 *                 Valid only when result.current is set; otherwise all refs absent.
 * @param[out] result Separate read authority and roles, never write or erase permission.
 * @note Configuration, backing media, output map and result do not overlap.
 * @return False for invalid arguments/configuration; otherwise explicit mount classification.
 */
bool fee_v2_mount(const fee_v2_config_t *cfg, const fee_v2_io_t *io,
    fee_v2_ref_t *map, size_t map_count, fee_v2_mount_t *result);

/**
 * @brief Status of one resumable read-only recovery job.
 * @note No map or current identity is publishable during BUSY, INVALID or CANCELLED.
 */
typedef enum {
    FEE_V2_STEP_BUSY = 0,
    FEE_V2_STEP_DONE,
    FEE_V2_STEP_INVALID,
    FEE_V2_STEP_CANCELLED
} fee_v2_step_t;

/** @brief Private cursor for bounded configuration validation and fingerprint. */
typedef struct {
    uint32_t crc;
    uint32_t live;
    uint32_t largest;
    uint32_t budget;
    uint16_t index;
} fee_v2_config_cursor_t;

typedef enum {
    FEE_V2_CONFIG_BUSY = 0,
    FEE_V2_CONFIG_VALID,
    FEE_V2_CONFIG_INVALID
} fee_v2_config_step_t;

#define FEE_V2_MAX_KEYS (1785U) /**< @brief Upper bound from maximum geometry and minimum record footprint. */

/**
 * @brief Caller-owned recovery state and bounded scratch.
 * @details Private fields; callers must not modify them until terminal.
 *          One caller map is reused across all physical scans and comparisons.
 */
typedef struct {
    const fee_v2_config_t *cfg;
    const fee_v2_io_t *io;
    fee_v2_ref_t *map;
    fee_v2_mount_t *mount_out;
    fee_v2_scan_t *scan_out;
    fee_v2_mount_t working_mount;
    fee_v2_scan_t scan;
    fee_v2_config_cursor_t config;
    fee_v2_step_t status;
    fee_v2_step_t terminal;
    uint32_t fingerprint;
    uint32_t data_end;
    uint32_t slot;
    uint32_t digest;
    uint32_t record_crc;
    uint32_t payload_cursor;
    uint32_t payload_remaining;
    uint32_t range_start;
    uint32_t range_end;
    uint32_t range_cursor;
    uint32_t later_slot;
    uint16_t map_count;
    uint16_t clear_cursor;
    uint16_t records;
    uint16_t next_key;
    uint16_t key_index;
    uint16_t data_offset;
    uint16_t compare_key;
    uint16_t compare_entries;
    uint16_t compare_slot;
    uint16_t compare_child_key;
    uint16_t compare_child_offset;
    uint16_t compare_shift;
    uint16_t compare_count;
    uint8_t stage;
    uint8_t range_next;
    uint8_t range_mode;
    uint8_t range_result;
    uint8_t header_state; /**< @brief First mirror's decoded header state. */
    uint8_t scan_purpose;
    uint8_t zone;
    uint8_t newest;
    uint8_t previous;
    uint8_t third;
    uint8_t compare_child;
    uint8_t compare_parent;
    uint8_t compare_round;
    uint8_t pending_mount;
    bool range_all_ff;
    bool range_occupied;
    bool closed_tail;
    bool checkpoint_record;
    bool compare_loaded;
    uint8_t front[FEE_V2_HEADER_BYTES];
    uint8_t tail[FEE_V2_HEADER_BYTES];
    uint8_t index[FEE_V2_INDEX_BYTES];
    uint8_t scratch[32];
    uint8_t peer[32];
} fee_v2_job_t;

/**
 * @brief Begin a cold-mount job without media access.
 * @param[out] job Zero-initialized new or previously terminal caller-owned job.
 * @param[out] map Exactly cfg->key_count allocated entries, invalid work storage until DONE.
 * @param[out] result Invalidated at entry; publication only at terminal DONE.
 * @return False for invalid start arguments; configuration validation continues in steps.
 *         A rejected idle begin invalidates result; it does not clear an arbitrary map length.
 * @note Config, callbacks, stable medium, result, map and job remain disjoint and owned
 *       by this caller until terminal. Busy reentry is rejected without changing the active job.
 */
bool fee_v2_mount_begin(fee_v2_job_t *job, const fee_v2_config_t *cfg, const fee_v2_io_t *io,
    fee_v2_ref_t *map, size_t map_count, fee_v2_mount_t *result);

/** @brief Begin one independent zone scan under the same ownership and map contract. */
bool fee_v2_scan_begin(fee_v2_job_t *job, const fee_v2_config_t *cfg, const fee_v2_io_t *io,
    uint8_t zone, fee_v2_ref_t *map, size_t map_count, fee_v2_scan_t *result);

/**
 * @brief Advance one bounded work unit: at most one checked callback.
 * @details Read at most 64 B or probe at most 1024 B; neither crosses a physical page.
 * @return Terminal states are stable; further calls perform no media access.
 */
fee_v2_step_t fee_v2_job_step(fee_v2_job_t *job);

/** @brief Request cancellation of BUSY job; subsequent steps clear map before CANCELLED. */
bool fee_v2_job_cancel(fee_v2_job_t *job);

/* Incremental CFG2 and verified-fingerprint decode shared by both entry paths. */
bool fee_v2_config_begin(const fee_v2_config_t *cfg, fee_v2_config_cursor_t *cursor);
fee_v2_config_step_t fee_v2_config_step(const fee_v2_config_t *cfg,
    fee_v2_config_cursor_t *cursor, uint32_t *fingerprint);
fee_v2_header_state_t fee_v2_decode_verified_header(const fee_v2_config_t *cfg, uint32_t fingerprint,
    uint8_t zone, const uint8_t bytes[FEE_V2_HEADER_BYTES], fee_v2_header_t *header);

/* Private codec helpers shared by the streaming scanner.
 * Require validated configuration, valid identity, non-null buffers and bounds. */
#define FEE_V2_CRC_INIT (0xffffffffUL)
uint32_t fee_v2_crc_update(uint32_t state, const uint8_t *data, size_t length);
uint32_t fee_v2_crc_finish(uint32_t state);
uint32_t fee_v2_record_crc_begin(const fee_v2_config_t *cfg, uint32_t fingerprint,
    const fee_v2_identity_t *identity, uint16_t slot, const uint8_t descriptor[8]);
uint32_t fee_v2_set_crc_begin(const fee_v2_config_t *cfg, uint32_t fingerprint);
uint32_t fee_v2_set_crc_key(uint32_t state, const fee_v2_key_t *key, bool present);
bool fee_v2_record_crc_matches(const uint8_t commit[8], uint32_t state);
void fee_v2_record_commit_encode(uint32_t state, uint8_t commit[8]);
/** @brief Binary search in a verified configuration with strictly increasing keys. */
bool fee_v2_find_key(const fee_v2_config_t *cfg, uint16_t key, uint16_t *index);

bool fee_v2_descriptor_encode(const fee_v2_config_t *cfg, uint16_t slot,
    uint16_t key, uint16_t offset, uint16_t length, uint8_t descriptor[8], uint16_t *key_index);
bool fee_v2_descriptor_decode(const fee_v2_config_t *cfg, uint16_t slot,
    const uint8_t descriptor[8], uint16_t *key_index, uint16_t *offset);

#endif
