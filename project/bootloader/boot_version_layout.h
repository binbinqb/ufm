/**
 * @file boot_version_layout.h
 * @brief Shared C/linker placement of the read-only version record in each slot.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_BOOT_VERSION_LAYOUT_H
#define UFM_BOOT_VERSION_LAYOUT_H

/* Plain integer constants: the scatter preprocessor uses them as well. */
#define UFM_VERSION_OFFSET        (0x400) /**< Immediately after vector window. */
#define UFM_VERSION_RESERVED_SIZE (0x40)  /**< Record plus reserved alignment space. */
#define UFM_VERSION_MAJOR         (1)
#define UFM_VERSION_MINOR         (0)
#define UFM_VERSION_PATCH         (0)

#endif
