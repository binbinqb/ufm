/**
 * @file    board_bsp.c
 * @brief   Board-owned MCU handles and idle hook.
 * @par File type
 * Board implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-29
 */
#include "board_bsp.h"
#include "ulp_cpu.h"
#include "drivers/cpu/cva/CVM014x.h"
#if CONFIG_MOD_GPIO == 1 || CONFIG_MOD_TIME == 1 || BOARD_CAN_ENABLED == 1
#include "drivers/cpu/startup/system_M014x.h"
#endif
#if CONFIG_MOD_GPIO == 1
#include "ulp/gpio.h"
#endif
#if CONFIG_MOD_TIME == 1
#include "ulp/sys_time.h"
#endif

/* 最小工程的唯一 MCU 实例；后续接入系统服务模块时由此处移交所有权。 */
McuType cvm_mcu;

#if CONFIG_MOD_GPIO == 1 || CONFIG_MOD_TIME == 1 || BOARD_CAN_ENABLED == 1
/** @brief Bind the SDK clock handle without changing the running clock tree. */
static void board_clock_bind(void)
{
    /* Match the SDK Mcu_Init clock parameters; only the software handle is set. */
    const ClockDrv_InitParamsType clock = {
        .fircFreq = CPU_INT_FAST_CLK_HZ,
        .sircFreq = CPU_INT_SLOW_CLK_HZ,
        .xtalClkFreq = CPU_XTAL_CLK_HZ,
        .rtcClkInFreq = 0U,
        .tclkFreq = {0U},
    };

    ClockDrv_Init(&cvm_mcu.clockDrv, ACG, APC, SCG, PCC, &clock);
}
#endif

#if CONFIG_MOD_GPIO == 1
int board_gpio_init(void)
{
    board_clock_bind();
    PinsDrv_Init(&cvm_mcu.pta, PORTA, GPIOA);
    PinsDrv_Init(&cvm_mcu.ptb, PORTB, GPIOB);
    PinsDrv_Init(&cvm_mcu.ptc, PORTC, GPIOC);
    PinsDrv_Init(&cvm_mcu.ptd, PORTD, GPIOD);
    PinsDrv_Init(&cvm_mcu.pte, PORTE, GPIOE);

    return gpio_init();
}
#endif

#if CONFIG_MOD_TIME == 1
void board_time_init(void)
{
    board_clock_bind();
    time_init();
}

/** @brief Dispatch the 1 ms tick to the existing UFM time service. */
void SysTick_Handler(void)
{
    time_isr();
}
#endif

#if BOARD_CAN_ENABLED == 1
void board_can_bind(void)
{
    FlexCanDrv_InitHwParType hw;

    board_clock_bind();
    /* Controller index and RAM block assignments follow the SDK Mcu_Init. */
#if CONFIG_DRIVER_CAN0 == 1
    hw.canInstanceIdx = 0U;
    hw.canRamNum = 3U;
    FlexCanDrv_Init(&cvm_mcu.flexCanDrv0, CAN0, PCC, SCG, SIM, &hw);
#endif
#if CONFIG_DRIVER_CAN1 == 1
    hw.canInstanceIdx = 1U;
    hw.canRamNum = 2U;
    FlexCanDrv_Init(&cvm_mcu.flexCanDrv1, CAN1, PCC, SCG, SIM, &hw);
#endif
#if CONFIG_DRIVER_CAN2 == 1
    hw.canInstanceIdx = 2U;
    hw.canRamNum = 1U;
    FlexCanDrv_Init(&cvm_mcu.flexCanDrv2, CAN2, PCC, SCG, SIM, &hw);
#endif
#if CONFIG_DRIVER_CAN3 == 1
    hw.canInstanceIdx = 3U;
    hw.canRamNum = 1U;
    FlexCanDrv_Init(&cvm_mcu.flexCanDrv3, CAN3, PCC, SCG, SIM, &hw);
#endif
}
#endif

void board_idle(void)
{
    __WFI();
}
