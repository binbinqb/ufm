/**
 * @file    driver.h
 * @brief   Execute one bounded APP Flash command from SRAM.
 * @details The caller owns the data buffer, interrupt mask, vectors and admission.
 *
 * @par File type
 * Public interface.
 * @par Status
 * Experimental.
 *
 * @author  OpenAI Codex
 * @date    2026-12-30
 * @version 1
 * @par Revision history
 * 1 | 2026-12-30 | OpenAI Codex | Initial APP sector and section operations.
 *
 * @note    The caller provides an exclusive RAM execution environment.
 * @warning A failed operation may already have changed Flash. Never retry blindly.
 */
#ifndef UFM_RAM_FLASH_DRIVER_H
#define UFM_RAM_FLASH_DRIVER_H

#include <stdint.h>

enum {
    FD_QUERY = 0, /**< Report the ABI without accessing the controller. */
    FD_ERASE = 1, /**< Erase and blank-check one sector. */
    FD_PROGRAM = 2, /**< Program a blank section and verify it. */
    FD_VERIFY = 3 /**< Compare one section against the input buffer. */
};

enum {
    FD_OK = 0,
    FD_INVALID = 1,
    FD_NOT_READY = 2,
    FD_ERASE_FAILED = 3,
    FD_BLANK_FAILED = 4,
    FD_PROGRAM_FAILED = 5,
    FD_VERIFY_FAILED = 6,
    FD_ABI_V1 = 0x46440100U
};

/**
 * @brief 同步执行一个命令，前台独占，调用期间不可重入。
 * @param operation QUERY 只返回 ABI；ERASE 处理一扇区；PROGRAM 和 VERIFY 处理一节。
 * @param address PFlash 绝对字节地址。擦除按 2048 B 对齐，写入和校验按 256 B 对齐。
 * @param data 调用者保留的 256 B RAM 缓冲，返回前保持不变。擦除传空指针。
 * @return QUERY 返回 FD_ABI_V1，其他命令返回 FD_OK 或错误码。失败不代表介质未改变。
 */
uint32_t fd_run(uint32_t operation, uint32_t address, uint8_t *data);
#endif
