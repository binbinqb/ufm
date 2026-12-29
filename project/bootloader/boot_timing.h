/**
 * @file boot_timing.h
 * @brief Schedule response-pending from clock OR completed work in the masked-IRQ case.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_TIMING_H
#define UFM_BOOT_TIMING_H
#include <stdbool.h>
#include <stdint.h>
/** @brief True after 1 s measured time or bounded work; never a hardware command deadline. */
static inline bool boot_pending_due(uint32_t now, uint32_t last, unsigned work, bool erasing)
{
    if ((uint32_t)(now - last) >= 1000U) {
        return true;
    }
    if (erasing) {
        return work >= 4U;  /* Sector erasure masks IRQs; SysTick can lose wall time. */
    }
    return work >= 32U;     /* Bounded CRC chunks; not byte count. */
}
#endif
