/**
 * @file    main.c
 * @brief   Enter the app foreground after SDK startup.
 * @details The application owns this loop. No periodic service is enabled.
 * @par File type
 * Application entry.
 * @author  UFM project generator
 * @date    2026-12-29
 */
#include "ulp/config.h"
#include "board.h"

/** @brief Boot 已建立时钟和 FPU，禁止重复配置运行中的 PLL。 */
void SystemInit(void)
{
    /* 保留 SDK 启动入口。 */
}

int main(void)
{
    /* 添加业务后按实际唤醒源安排前台任务。 */
    for (;;) {
        board_idle();
    }
}
