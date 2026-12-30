/**
 * @file    main.c
 * @brief   Enter the standalone CVM0146 foreground after SDK startup.
 * @details The application owns this loop. No periodic service is enabled.
 * @par File type
 * Application entry.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-29
 */
#include "ulp/config.h"
#include "board_bsp.h"

int main(void)
{
    /* 启动代码已经建立系统时钟。添加业务后按实际唤醒源安排前台任务。 */
    for (;;) {
        board_idle();
    }
}
