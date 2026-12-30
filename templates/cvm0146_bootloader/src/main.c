/**
 * @file    main.c
 * @brief   Enter the bootloader foreground after SDK startup.
 * @details The application owns this loop. No periodic service is enabled.
 * @par File type
 * Application entry.
 * @author  UFM project generator
 * @date    2026-12-29
 */
#include "ulp/config.h"
#include "board.h"

int main(void)
{
    /* 添加业务后按实际唤醒源安排前台任务。 */
    for (;;) {
        board_idle();
    }
}
