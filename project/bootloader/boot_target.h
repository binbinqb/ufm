/**
 * @file boot_target.h
 * @brief CVM0146 EVB implementation of the boot image and physical strap contracts.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_TARGET_H
#define UFM_BOOT_TARGET_H
#include "boot_image.h"

extern const boot_flash_t boot_target_flash;
/** @brief Capture active-low S2 once at startup. A pin error never grants permission. */
bool boot_target_strap(void);
/** @brief True only for explicit engineering build AND the latched physical strap. */
bool boot_target_write_enabled(void);
/** @brief Enter an already validated APP before Boot starts CAN, SysTick or watchdog. */
void boot_target_jump(uint32_t length);
#endif
