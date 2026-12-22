/**
 * @file    system_cvm0146.c
 * @brief   Establish the CVM0146 system clock before entering the C runtime.
 * @details Reset_Handler masks IRQs and sets MSP before calling SystemInit.
 *          No initialized RAM, millisecond tick, console or application I/O is available.
 * @note    Boot handoff requires PLL consumers quiescent and PLL divider gates off
 *          per RM 27.1.2.4; this is not a live clock-tree reconfiguration.
 * @par File type
 * CPU startup implementation; the clock settings follow CVA's system_M014x.c.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-22
 */
/*
 * Copyright (c) 2022, Shenzhen CVA Innovation CO.,LTD
 * All rights reserved.
 *
 * Shenzhen CVA Innovation CO.,LTD (CVA chip) is supplying this file for use
 * exclusively with CVA's microcontroller products. This file can be freely
 * distributed within development tools that are supporting such microcontroller
 * products.
 *
 * THIS SOFTWARE IS PROVIDED "AS IS".  NO WARRANTIES, WHETHER EXPRESS, IMPLIED
 * OR STATUTORY, INCLUDING, BUT NOT LIMITED TO, IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE APPLY TO THIS SOFTWARE.
 * CVA SHALL NOT, IN ANY CIRCUMSTANCES, BE LIABLE FOR SPECIAL, INCIDENTAL,
 * OR CONSEQUENTIAL DAMAGES, FOR ANY REASON WHATSOEVER.
 */

#include <stdbool.h>
#include "drivers/cpu/startup/system_M014x.h"
#include "drivers/cpu/cpu_drv.h"

#define CLOCK_POLL_READS    (1048576UL) /**< @brief Maximum register reads per startup wait, not milliseconds. */
#define CLOCK_SOURCE_FIRC   (0U)        /**< @brief FIRC selection in ACG_SYS and ACG_ST.SYS_ST. */
#define CLOCK_SOURCE_PLL    (2U)        /**< @brief PLL selection in ACG_SYS and ACG_ST.SYS_ST. */

enum clock_failure {
    CLOCK_FIRC_READY = 1,
    CLOCK_FIRC_SWITCH,
    CLOCK_SOSC_READY,
    CLOCK_SOSC_SETTLE,
    CLOCK_PLL_LOCK,
    CLOCK_PLL_SWITCH
};

/* Written only on failure, before .bss initialization. Read using the
 * debugger at the stop; this is not a persistent or application status. */
static volatile uint32_t startup_clock_failure;

static void stop_startup(enum clock_failure cause)
{
    startup_clock_failure = (uint32_t)cause;
    AcgReg_SetLockKey(ACG, 0);
    ScgReg_SetLockKey(SCG, 0);

    /* Clock not confirmed: never return to Reset_Handler or feed a watchdog.
     * A Boot-owned watchdog may still reset the chip. */
    for (;;) {
        __NOP();
    }
}

static bool acg_status_matches(uint32_t mask, uint32_t expected)
{
    uint32_t reads_left;

    for (reads_left = CLOCK_POLL_READS; reads_left > 0U; --reads_left) {
        if ((ACG->ST & mask) == expected) {
            return true;
        }
    }
    return false;
}

#if defined(_USE_EXT_OSC_)
static void wait_crystal_settle(void)
{
    uint32_t reads_left;
    /* Preserve the SDK settle interval in core cycles. SysTick is polled
     * directly (no IRQ); a stalled COUNTFLAG cannot defeat the CPU budget. */
    SysTick->LOAD = 48000U;
    SysTick->VAL = 0U;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
    for (reads_left = CLOCK_POLL_READS; reads_left > 0U; --reads_left) {
        if ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) != 0U) {
            break;
        }
    }
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk;
    SysTick->LOAD = 0U;
    SysTick->VAL = 0U;
    if (reads_left == 0U) {
        stop_startup(CLOCK_SOSC_SETTLE);
    }
}
#endif

/** @brief Set up the 120 MHz profile; return only after the hardware selects PLL. */
void SystemInit(void)
{
    CACHE->CTRL = 0x1C7U;
    SimReg_SetFlashPFlsPfbEn(SIM, 1);
    AcgReg_SetLockKey(ACG, 0xFA8623E4U);
    ScgReg_SetLockKey(SCG, 0x53436D65U);

    /* Boot may leave SYS on another source. Confirm FIRC before relaxing
     * flash wait states or reprogramming PLL. */
    if (!acg_status_matches(ACG_ST_FIRC_RDY_MASK, ACG_ST_FIRC_RDY_MASK)) {
        stop_startup(CLOCK_FIRC_READY);
    }
    if (AcgReg_GetSysSrcSys(ACG) != CLOCK_SOURCE_FIRC ||
        AcgReg_GetStSysSt(ACG) != CLOCK_SOURCE_FIRC) {
        AcgReg_SetSysSrcSys(ACG, CLOCK_SOURCE_FIRC);
        if (!acg_status_matches(ACG_ST_SYS_ST_MASK, 0U)) {
            stop_startup(CLOCK_FIRC_SWITCH);
        }
        FtfcReg_SetFcnfgBusReadTm(FTFC, 0);
    }

#if defined(_USE_EXT_OSC_)
    AcgReg_SetEnSosc(ACG, 0);
    AcgReg_SetOscRange(ACG, 3);
    AcgReg_SetEnSosc(ACG, 1);
    if (!acg_status_matches(ACG_ST_SOSC_RDY_MASK, ACG_ST_SOSC_RDY_MASK)) {
        stop_startup(CLOCK_SOSC_READY);
    }
#endif
    AcgReg_SetEnPll(ACG, 0);
#if defined(_USE_EXT_OSC_)
    AcgReg_SetPllClkIn(ACG, 2); /* 16 MHz crystal * 45 / 3 / 2 = 120 MHz. */
    AcgReg_SetPllPreDiv(ACG, 0);
    AcgReg_SetPllM(ACG, 45);
#else
    AcgReg_SetPllClkIn(ACG, 0); /* 48 MHz FIRC * 15 / 3 / 2 = 120 MHz. */
    AcgReg_SetPllPreDiv(ACG, 0);
    AcgReg_SetPllM(ACG, 15);
#endif
    AcgReg_SetPllFbkSel(ACG, 0);
    AcgReg_SetPllPosDiv(ACG, 3);
    ScgReg_SetPllCfgDiv1(SCG, 0);
    ScgReg_SetPllCfgDiv2(SCG, 0);
#if defined(_USE_EXT_OSC_)
    wait_crystal_settle();
#endif
    AcgReg_SetEnPll(ACG, 1);
    if (!acg_status_matches(ACG_ST_PLL_LOCK_MASK, ACG_ST_PLL_LOCK_MASK)) {
        stop_startup(CLOCK_PLL_LOCK);
    }

    /* PLL locked -> set bus dividers and flash latency -> request PLL
     * -> confirm the active source. A write to SRC_SYS is not confirmation. */
    AcgReg_SetSysDivCore(ACG, 0);
    ScgReg_SetCsrDivApb(SCG, 1);
    ScgReg_SetCsrDivCntFls(SCG, 14);
    FtfcReg_SetFcnfgBusReadTm(FTFC, 2);
    AcgReg_SetSysSrcSys(ACG, CLOCK_SOURCE_PLL);
    if (!acg_status_matches(ACG_ST_SYS_ST_MASK | ACG_ST_PLL_LOCK_MASK,
                            (CLOCK_SOURCE_PLL << ACG_ST_SYS_ST_SHIFT) | ACG_ST_PLL_LOCK_MASK)) {
        stop_startup(CLOCK_PLL_SWITCH);
    }

    AcgReg_SetLockKey(ACG, 0);
    ScgReg_SetLockKey(SCG, 0);
    SCB->CPACR |= (0xFUL << 20U); /* CP10 and CP11: full access. */
    AIPS->PACRA = 0;
    AIPS->PACRB = 0;
    AIPS->PACRC = 0;
    AIPS->PACRD = 0;
    AIPS->PACRE = 0;
    AIPS->PACRF = 0;
    AIPS->PACRG = 0;
    AIPS->PACRH = 0;
}
