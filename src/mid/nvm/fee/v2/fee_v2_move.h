/**
 * @file fee_v2_move.h
 * @brief Private incremental checkpoint migration with caller-owned storage.
 * @details 私有 V2 检查点搬运。只写空白目标，不提供擦除接口。
 * @par Status
 * Experimental, FEE03c-2b.
 * @date 2026-12-27
 */
#ifndef FEE_V2_MOVE_H
#define FEE_V2_MOVE_H

#include "fee_v2_append.h"

typedef enum {
    FEE_V2_MOVE_REJECTED = 0,
    FEE_V2_MOVE_BUSY,
    FEE_V2_MOVE_CANCELLED,
    FEE_V2_MOVE_FAILED,
    FEE_V2_MOVE_UNKNOWN,
    FEE_V2_MOVE_RETIRE_PENDING
} fee_v2_move_status_t;

/** @brief 调用者静态分配并清零。运行时成员由搬运器独占。 */
typedef struct {
    fee_v2_job_t scan;
    fee_v2_mount_t mount;
    const fee_v2_config_t *cfg;
    const fee_v2_append_io_t *io;
    fee_v2_ref_t *map;
    fee_v2_header_t header;
    fee_v2_move_status_t status;
    fee_v2_move_status_t terminal;
    uint32_t digest;
    uint32_t record_crc;
    uint16_t key;
    uint16_t slot;
    uint16_t data;
    uint16_t cursor;
    uint16_t address;
    uint8_t stage;
    uint8_t next;
    uint8_t mirror;
    bool comparing;
    bool changed;
    bool seal_started;
    uint8_t encoded[FEE_V2_HEADER_BYTES];
    uint8_t phrase[FEE_V2_PHRASE_BYTES];
} fee_v2_move_t;

/** @brief 调用方保证控制器稳定、介质独占、配置不变，所有缓冲互不重叠。 */
bool fee_v2_move_begin(fee_v2_move_t *job, const fee_v2_config_t *cfg,
    const fee_v2_append_io_t *io, fee_v2_ref_t *map, size_t count);

/** @brief 每步最多一次介质回调。仅 RETIRE_PENDING 可读 mount 和索引，不能据此擦除。 */
fee_v2_move_status_t fee_v2_move_step(fee_v2_move_t *job);

/** @brief 取消后仍须推进到终态。UNKNOWN 须先确认控制器稳定再独立挂载。 */
bool fee_v2_move_cancel(fee_v2_move_t *job);

#endif
