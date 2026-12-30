/**
 * @file    driver.c
 * @brief   Run the CVM0146 SDK commands and check each operation.
 * @details The controller context lives on the stack. No writable global state or startup code.
 *
 * @par File type
 * Implementation.
 * @par Status
 * ABI 2, target integration pending.
 *
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-30
 *
 * @note    The caller provides an exclusive RAM execution environment.
 * @warning A failed operation may already have changed Flash. Never retry blindly.
 */
/* fd_run -> 参数和运行环境检查 -> 原厂 SDK
 *   ERASE   -> 擦一个扇区 -> 控制器判空
 *   PROGRAM -> 控制器判空 -> 写 256 B -> 逐个 8 B 校验
 *   VERIFY  -> 逐个 8 B 校验
 * 每次命令结束都检查 CCIF 和错误标志。调用方管理整包事务。
 */
#include "driver.h"
#include "boot_layout.h"
#include "drivers/cpu/cva/CVM014x.h"
#include "drivers/flash/flash_drv.h"
#include <stddef.h>

#define FD_BUFFER             0x2000A000U /**< @brief Fixed caller-owned staging address. */
#define FD_COMMIT_RECORD_SIZE 16U         /**< @brief Valid bytes in the first commit section. */
#define FD_REQUIRED (FTFC_FSTAT_RAMRDY_MASK | FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK)
#define FD_ERRORS (FTFC_FSTAT_ACCERR_MASK | FTFC_FSTAT_PVIOL_MASK | FTFC_FSTAT_RDCOLERR_MASK | \
                   FTFC_FSTAT_RSPERR_MASK | FTFC_FSTAT_ERSA_REQ_MASK | FTFC_FSTAT_EEERDY_MASK | \
                   FTFC_FSTAT_FL_ERRF_MASK | FTFC_FSTAT_MGSTAT0_MASK | FTFC_FSTAT_FTFC_SECF_MASK | \
                   FTFC_FSTAT_FTFC_DEDF_MASK | FTFC_FSTAT_AHB_SECF_MASK | FTFC_FSTAT_AHB_DEDF_MASK)

#if BOOT_PROGRAM_SIZE != 256U || BOOT_SECTOR_SIZE != FLASHDRV_PFLASH_SECTOR_SIZE
#error Flash geometry mismatch
#endif

/** @brief 不清除继承的错误，也不允许 SDK 切换 FlexRAM 模式。 */
static bool media_ready(void)
{
    const uint32_t status = FTFC->FSTAT;
    if ((status & FD_REQUIRED) != FD_REQUIRED || (status & FD_ERRORS) != 0U) {
        return false;
    }
    if (FtfcReg_GetFcnfgErsSus(FTFC) != 0U) {
        return false;
    }
    return FtfcReg_GetFcnfgCcifIE(FTFC) == 0U;
}

/** @brief 命令发出后，在硬件空闲前不能返回可能位于 Flash 的调用者。 */
static bool command_ok(FlashDrv_Status result)
{
    while ((FTFC->FSTAT & FTFC_FSTAT_CCIF_MASK) == 0U) {
        __NOP();
    }
    if (result != FLASHDRV_STATUS_SUCCESS) {
        return false;
    }
    return media_ready();
}

static uint32_t verify_section(FlashDrvType *controller, uint32_t address, uint8_t *data)
{
    for (uint32_t i = 0U; i < BOOT_PROGRAM_SIZE; i += BOOT_PHRASE_SIZE) {
        uint32_t *phrase = (uint32_t *)(uintptr_t)(address + i);
        FlashDrv_Status result = FlashDrv_CheckPhrase(controller, phrase, data + i);
        if (!command_ok(result)) {
            return FD_VERIFY_FAILED;
        }
    }
    return FD_OK;
}

/** @brief 装载方先切到 RAM 向量和安全异常处理程序，负责复位后的时钟与栈。 */
static bool environment_ready(void)
{
    if (__get_PRIMASK() == 0U || SCB->VTOR != 0x1FFF0400U) {
        return false;
    }
    const volatile uint32_t *vectors = (const volatile uint32_t *)SCB->VTOR;
    for (unsigned i = 2U; i <= 3U; ++i) {
        const uint32_t handler = vectors[i];
        if (handler < 0x1FFF0800U || handler >= 0x20000000U || (handler & 1U) == 0U) {
            return false;
        }
    }
    if ((CACHE->CTRL & (CACHE_CTRL_EN_MASK | CACHE_CTRL_PFB_EN_MASK)) != 0U) {
        return false;
    }
    if (SimReg_GetFlashPFlsPfbEn(SIM) != 0U) {
        return false;
    }
    return media_ready();
}

static bool target_valid(uint32_t operation, uint32_t address, uint32_t size,
                         const uint8_t *data)
{
    if (address == BOOT_META_BASE) {
        if (operation == FD_ERASE) {
            return true;
        }
        /* The Boot transaction owns the record; no data may occupy its padding. */
        for (uint32_t i = FD_COMMIT_RECORD_SIZE; i < BOOT_PROGRAM_SIZE; ++i) {
            if (data[i] != UINT8_MAX) {
                return false;
            }
        }
        return true;
    }
    if (address < BOOT_APP_BASE || address > BOOT_APP_LIMIT - size) {
        return false;
    }
    return address % size == 0U;
}

__attribute__((section(".fd_entry")))
uint32_t fd_run(uint32_t operation, uint32_t address, uint8_t *data)
{
    uint32_t size = BOOT_PROGRAM_SIZE;
    if (operation == FD_QUERY) {
        return FD_ABI_V2;
    }
    if (operation == FD_ERASE) {
        size = BOOT_SECTOR_SIZE;
        if (data != NULL) {
            return FD_INVALID;
        }
    } else {
        if (operation != FD_PROGRAM && operation != FD_VERIFY) {
            return FD_INVALID;
        }
        if ((uintptr_t)data != FD_BUFFER) {
            return FD_INVALID;
        }
    }
    if (!target_valid(operation, address, size, data)) {
        return FD_INVALID;
    }
    if (!environment_ready()) {
        return FD_NOT_READY;
    }

    FlashDrvType controller;
    controller.callback = NULL;
    FlashDrv_Init(&controller, FTFC);
    uint32_t *dest = (uint32_t *)(uintptr_t)address;
    FlashDrv_Status result;
    if (operation == FD_ERASE) {
        result = FlashDrv_EraseSector(&controller, dest, FLASHDRV_SCTERS_ONEPULSE);
        if (!command_ok(result)) {
            return FD_ERASE_FAILED;
        }
        result = FlashDrv_Read1sSection(&controller, dest, size);
        if (!command_ok(result)) {
            return FD_BLANK_FAILED;
        }
        return FD_OK;
    }
    if (operation == FD_PROGRAM) {
        result = FlashDrv_Read1sSection(&controller, dest, size);
        if (!command_ok(result)) {
            return FD_BLANK_FAILED;
        }
        result = FlashDrv_ProgramSection(&controller, dest, size, data);
        if (!command_ok(result)) {
            return FD_PROGRAM_FAILED;
        }
    }
    return verify_section(&controller, address, data);
}
