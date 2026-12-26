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
bool fee_v2_descriptor_decode(const fee_v2_config_t *cfg, uint16_t slot,
    const uint8_t descriptor[8], uint16_t *key_index, uint16_t *offset);

#endif
