/**
 * @file boot_version_target.c
 * @brief APP-local read of the installed Boot's fixed read-only version record.
 * @details No tester-selected address and no flash command or flag writes.
 *          A synchronous flash bus fault remains a target validation boundary.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_version_target.h"
#include "boot_version_layout.h"
#include "boot_layout.h"
#include "board_bsp.h"
#include "ulp/sys.h"
#include <stddef.h>

#if UFM_VERSION_OFFSET % 8 != 0 || BOOT_VERSION_RECORD_SIZE > UFM_VERSION_RESERVED_SIZE
#error "Invalid version record alignment/reservation"
#endif
#if UFM_VERSION_OFFSET + BOOT_VERSION_RECORD_SIZE > BOOT_APP_BASE
#error "Installed Boot version record outside Boot slot"
#endif

static uint8_t snapshot[BOOT_VERSION_RECORD_SIZE];

static bool media_read_ok(void)
{
    if (!board_media_ready()) {
        return false;
    }
    if (FtfcReg_GetFstatAhbDedF(cvm_mcu.flashDrv.reg) != 0U) {
        return false;
    }
    return FtfcReg_GetFstatAhbSecF(cvm_mcu.flashDrv.reg) == 0U;
}

const uint8_t *boot_version_read_installed(void)
{
    /* The Boot slot starts at zero. Offset and size are compile-time contracts
     * shared with the linker, never sourced from a diagnostic request. */
    const volatile uint32_t *record = (const volatile uint32_t *)(uintptr_t)UFM_VERSION_OFFSET;
    if (!media_read_ok()) {
        return NULL;
    }
    for (unsigned i = 0U; i < BOOT_VERSION_RECORD_SIZE; i += 4U) {
        uint32_t value = record[i / 4U];
        if (!media_read_ok()) {
            return NULL;
        }
        for (unsigned j = 0U; j < 4U; ++j) {
            snapshot[i + j] = (uint8_t)(value >> (j * 8U));
        }
    }
    return snapshot;
}
