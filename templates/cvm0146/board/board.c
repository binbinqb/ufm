/**
 * @file    board.c
 * @brief   Wait for an interrupt without driving board outputs.
 * @par File type
 * Board implementation.
 * @author  UFM project generator
 * @date    2026-12-29
 */
#include "board.h"
#include "drivers/cpu/cva/CVM014x.h"

void board_idle(void)
{
    __WFI();
}
