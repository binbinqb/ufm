/**
 * @file    driver.h
 * @brief   Execute one restricted APP or commit Flash operation from SRAM.
 * @details The caller owns the data buffer, interrupt mask, vectors and admission.
 *
 * @par File type
 * Public interface.
 * @par Status
 * ABI 2, target integration pending.
 *
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-30
 * @version 2
 * @par Revision history
 * 2 | 2026-12-30 | binbina | Restrict commit erase and program/verify to its defined region.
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
    FD_ABI_V2 = 0x46440200U
};

/**
 * @brief Execute one operation in the exclusive foreground. Not reentrant.
 * @param[in] operation QUERY reports ABI; ERASE handles one sector; PROGRAM
 *                      and VERIFY handle one section.
 * @param[in] address Absolute PFlash address. Align to 2048 B for ERASE or
 *                    256 B for PROGRAM/VERIFY. Only APP and the commit base
 *                    are writable; commit bytes 16 through 255 must be FF.
 * @param[in] data Fixed 256 B staging buffer at 0x2000A000; NULL for ERASE.
 *                 Keep its contents stable until return.
 * @return FD_ABI_V2 for QUERY, or FD_OK after physical completion and checking.
 *         An error does not imply unchanged Flash.
 */
uint32_t fd_run(uint32_t operation, uint32_t address, uint8_t *data);
#endif
