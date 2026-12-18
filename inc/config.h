#ifndef __CONFIG_H__
#define __CONFIG_H__

// 系统配置
#define CONFIG_BCMPLC_MINI 1      // 启用最小系统
#define CONFIG_PDIOX2BCMPLC 0     // 禁用IO扩展
#define WITH_CAN_CFG 0            // 禁用CAN

// 功能开关
#define CONFIG_USE_LED 1          // 保留LED功能用于调试
#define CONFIG_USE_UART 0         // 禁用UART
#define CONFIG_USE_CAN 0          // 禁用CAN
#define CONFIG_USE_SPI 0          // 禁用SPI
#define CONFIG_USE_I2C 0          // 禁用I2C

// 系统参数
#define SYS_PRIORITY_TOP 0        // 最小中断优先级

#endif
