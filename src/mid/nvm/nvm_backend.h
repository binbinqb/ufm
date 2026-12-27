/**
 * @file nvm_backend.h
 * @brief NVM 的私有存储接口。每个产品只链接一份实现。
 */
#ifndef UFM_NVM_BACKEND_H
#define UFM_NVM_BACKEND_H

#include "nvm_cvm0146.h"

/** @brief 业务数据加一个 CRC8 字节，不含对齐填充。 */
#define CVM_NVM_RECORD_BYTES (CVM_NVM_SIZE + 1U)

/** @brief 计算 NVM 与 V1 共用的 CRC8，长度以字节为单位。 */
uint8_t cvm_nvm_crc8(void *data, uint32_t length);

/** @brief 提交读写和查询状态。受理请求后由前台继续推进。 */
extern const Nvm_MethodType nvm_backend_ops;

/** @brief 初始化后端，须先于 Nvm_Configure 调用。 */
void nvm_backend_init(void);

/** @brief 每轮先推进后端，再由 NVM 查询结果。 */
void nvm_backend_update(void);

#endif
