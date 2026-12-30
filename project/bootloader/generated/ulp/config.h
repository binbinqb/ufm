/**
 * @file    config.h
 * @brief   CVM0146 paired product build configuration.
 * @note    Generated from config/project.config. Stack/heap sizes are in bytes; CAN queues count frames.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-29
 */
#pragma once
#define CONFIG_BOARD_ERP 0
#define CONFIG_BOARD_NAME "CVM0146-EVB"
#define CONFIG_CANIF_RX_QUEUE_SIZE 32
#define CONFIG_CANIF_TX_QUEUE_SIZE 16
#define CONFIG_CORE_CM4 1
#define CONFIG_CORE_MHZ 120
#define CONFIG_CPU_CVM0146 1
#define CONFIG_DRIVER_CAN0 1
#define CONFIG_DRIVER_GPIO 1
#define CONFIG_HEAP_SIZE 0x100
#define CONFIG_HSE_VALUE 16000000
#define CONFIG_IWDG_INTERVAL 4000
#define CONFIG_LSE_VALUE 32768
#define CONFIG_MOD_GPIO 1
#define CONFIG_MOD_TIME 1
#define CONFIG_STACK_SIZE 0x800
#define CONFIG_SYS_LINE_SIZE 16
#define CONFIG_TARGET_HEX 1
#define CONFIG_UV5 1
