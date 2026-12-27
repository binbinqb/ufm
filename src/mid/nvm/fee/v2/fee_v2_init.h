/**
 * @file fee_v2_init.h
 * @brief 私有首次建区作业。只允许向已确认空白的 A、B 写入空检查点。
 * @date 2026-12-27
 */
#ifndef FEE_V2_INIT_H
#define FEE_V2_INIT_H

#include "fee_v2_append.h"

typedef enum {
    FEE_V2_INIT_IDLE = 0,
    FEE_V2_INIT_BUSY,
    FEE_V2_INIT_DENIED,    /**< 未获授权或授权被撤销。 */
    FEE_V2_INIT_UNSAFE,    /**< 介质证据不足，保留现场。 */
    FEE_V2_INIT_FAILED,    /**< 参数、编程或校验失败。 */
    FEE_V2_INIT_UNKNOWN,   /**< 写结果未确认，禁止自动重发。 */
    FEE_V2_INIT_CANCELLED,
    FEE_V2_INIT_READY      /**< 已独立确认两代空检查点。 */
} fee_v2_init_status_t;

/** @brief 调用方清零并独占。停下时保留目标区、阶段和短语位置供排查。 */
typedef struct {
    fee_v2_job_t scan;
    fee_v2_mount_t mount;
    const fee_v2_config_t *cfg;
    const fee_v2_append_io_t *io;
    fee_v2_ref_t *map;
    fee_v2_init_status_t status;
    uint32_t digest;
    uint16_t key;
    uint16_t offset;
    uint8_t stage;
    uint8_t zone;
    uint8_t index;
    uint8_t encoded[FEE_V2_HEADER_BYTES];
} fee_v2_init_t;

/** @brief 只安排首次扫描。配置、工作索引和介质须独占，索引仅作临时空间。 */
bool fee_v2_init_begin(fee_v2_init_t *job, const fee_v2_config_t *cfg,
    const fee_v2_append_io_t *io, fee_v2_ref_t *map, size_t count);

/**
 * @brief 每步最多一次介质操作。仅在产品确认首次配置权限和范围时传 true。
 * @note 撤权即取消后续操作。UNKNOWN 后保持独占和缓冲，待控制器空闲再独立挂载。
 *       终态不提供业务索引，重新开始前需再次取得首次配置权限。
 */
fee_v2_init_status_t fee_v2_init_step(fee_v2_init_t *job, bool authorized);

/** @brief 仅在两步之间取消，已写内容保留，不能撤销已发出的命令。 */
bool fee_v2_init_cancel(fee_v2_init_t *job);

#endif
