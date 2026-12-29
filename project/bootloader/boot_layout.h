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
#define BOOT_PHRASE_SIZE  8U                   /**< Program unit, in bytes. */
#define BOOT_BLOCK_MAX    256U                 /**< Payload bytes per transfer. */

#endif
