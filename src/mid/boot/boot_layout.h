/**
 * @file boot_layout.h
 * @brief Single-slot CVM0146 bench image layout; limits are exclusive.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef BOOT_LAYOUT_H
#define BOOT_LAYOUT_H

#include <stdint.h>

#define BOOT_APP_BASE     UINT32_C(0x00010000) /**< Fixed application vector base. */
#define BOOT_APP_LIMIT    UINT32_C(0x000EF800) /**< First byte outside the payload. */
#define BOOT_META_BASE    BOOT_APP_LIMIT       /**< Dedicated commit sector. */
#define BOOT_SECTOR_SIZE  UINT32_C(2048)       /**< Erase unit, in bytes. */
#define BOOT_PHRASE_SIZE   8U                  /**< Read and logical length alignment. */
#define BOOT_PROGRAM_SIZE  256U                /**< PFlash section program unit, in bytes. */
#define BOOT_BLOCK_MAX     BOOT_PROGRAM_SIZE   /**< Payload bytes per transfer. */

#if BOOT_BLOCK_MAX != 256U || BOOT_SECTOR_SIZE % BOOT_PROGRAM_SIZE != 0U
#error "Invalid PFlash section geometry"
#endif
#if BOOT_APP_BASE % BOOT_SECTOR_SIZE != 0U || BOOT_META_BASE % BOOT_SECTOR_SIZE != 0U
#error "APP and metadata must own complete sectors"
#endif
#endif
