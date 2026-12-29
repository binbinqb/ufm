/**
 * @file config.h
 * @brief Standalone diagnostic EVB images. Do not inherit production or historical defaults.
 * @author binbina <qingbinjia@qq.com>
 */
#ifndef UFM_EVB_MAINT_CONFIG_H
#define UFM_EVB_MAINT_CONFIG_H
#define CONFIG_CORE_CM4          1      /**< Cortex-M4. */
#define CONFIG_CPU_CVM0146       1      /**< Only supported target. */
#define CONFIG_CORE_MHZ          120    /**< Shared Boot/APP clock contract. */
#define CONFIG_HSE_VALUE         16000000
#define CONFIG_LSE_VALUE         32768
#define CONFIG_IWDG_INTERVAL     4000   /**< Existing UFM maintenance watchdog in ms. */
#define CONFIG_DRIVER_GPIO       1
#define CONFIG_DRIVER_CAN0       1
#define CONFIG_BOARD_ERP         0
#define CONFIG_BOARD_NAME        "CVM0146-EVB"
#define CONFIG_UV5               1
#define CONFIG_TARGET_HEX        1
#define CONFIG_STACK_SIZE        800
#define CONFIG_HEAP_SIZE         100
#define CONFIG_SYS_LINE_SIZE     16
#endif
