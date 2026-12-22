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

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include "wdg_drv.h"
#include "wdg_reg.h"
#include "drivers/cpu/cmsis/cmsis_compiler.h"
#include <stddef.h>

/*******************************************************************************
 * the defines
 ******************************************************************************/

#define WDGDRV_REFRESH_VALUE        (0xB480A602U) /* refresh wdg counter value */
#define WDGDRV_UNLOCK_VALUE         (0xD928C520U) /* unlock wdg reg */
#define WDGDRV_TO_RESET_VALUE       (0xFFFFU)     /* the wdg TOVAL configuration default value */
#define WDGDRV_WIN_RESET_VALUE      (0x0U)        /* the wdg WIN configuration default value */
#define WDGDRV_CLEAR_INT_FLAG_VALUE (0x1U)        /* W1C, the wdg clear interrupt flag value */
#define WDGDRV_CLEAR_TST_FLAG_VALUE (0x1U)        /* W1C, the wdg clear test flag value */

/* Unlock WDG register */
#define WDGDRV_UNLOCK(x)            ((x)->CNT = WDGDRV_UNLOCK_VALUE)

/*******************************************************************************
 * the typedefs
 ******************************************************************************/

/*******************************************************************************
 * the globals
 ******************************************************************************/

/*******************************************************************************
 * the functions
 ******************************************************************************/

void WdgDrv_Init(WdgDrvType *obj, struct _WdgRegType_ *reg)
{
    obj->reg = reg;
}

/** @brief Build the CS value in RAM; both the original and the checked API use it.
 *  @param[in] config Driver configuration; TEST is a separate register.
 *  @return CS request bits, including any requested W1C interrupt flag.
 */
static uint32_t WdgDrv_BuildCs(const WdgDrv_ConfigureType *config)
{
    WdgRegType image = {0};

    WdgReg_SetClockSource(&image, (uint8_t)config->clkSource);
    WdgReg_EnableWinMode(&image, config->winEnable);
    WdgReg_EnablePrescaler(&image, config->prescalerEnable);
    WdgReg_EnableInterrupt(&image, config->intEnable);
    WdgReg_EnableUpdate(&image, config->updateEnable);
    WdgReg_EnableDebugMode(&image, config->debugModeEnable);
    WdgReg_EnableStopMode(&image, config->stopModeEnable);
    WdgReg_ClearInterruptFlag(&image, config->flag);
    WdgReg_Enable(&image, config->enable);
    return image.CS;
}

/** @brief Issue the three consecutive protected writes; caller owns interrupt masking.
 *  @param[in,out] reg Watchdog register bank.
 *  @param[in] cs Prepared CS word.
 *  @param[in] timeoutCounts Timeout in watchdog counter ticks.
 */
__STATIC_FORCEINLINE void WdgDrv_WriteConfig(WdgRegType *reg, uint32_t cs, uint32_t timeoutCounts)
{
    WDGDRV_UNLOCK(reg);
    reg->CS = cs;
    reg->TOVAL = timeoutCounts;
}

/** @brief Poll status without depending on SysTick or changing PRIMASK.
 *  @param[in] reg Watchdog register bank.
 *  @param[in] mask Required CS status bits.
 *  @param[in] readsLeft Maximum reads, including the final permitted observation.
 *  @return True if all requested bits were observed within the budget.
 */
static bool WdgDrv_WaitStatus(const WdgRegType *reg, uint32_t mask, uint32_t readsLeft)
{
    for (; readsLeft != 0U; --readsLeft) {
        if ((WdgReg_GetCsVal(reg) & mask) == mask) {
            return true;
        }
    }
    return false;
}

/** @brief Compare the running counter profile, not stale flags or an inactive WIN threshold.
 *  @param[in] obj Bound watchdog instance.
 *  @param[in] config Requested normal-mode profile; TEST encodings 0 and 1 are equivalent.
 *  @return True if the actual operating mode and timeout match the request.
 */
static bool WdgDrv_MatchesRunProfile(const WdgDrvType *obj, const WdgDrv_ConfigureType *config)
{
    WdgDrv_ConfigureType actual;
    WdgDrv_GetCurrentConfig(obj, &actual);
    if (actual.testMode > WDGDRV_TEST_MODE_USER) {
        return false;
    }
    if (actual.timeoutValue != config->timeoutValue || actual.clkSource != config->clkSource) {
        return false;
    }
    if (actual.prescalerEnable != config->prescalerEnable || actual.winEnable != config->winEnable) {
        return false;
    }
    if (actual.enable != config->enable || actual.intEnable != config->intEnable) {
        return false;
    }
    if (actual.debugModeEnable != config->debugModeEnable || actual.stopModeEnable != config->stopModeEnable) {
        return false;
    }
    return actual.updateEnable == config->updateEnable;
}

/** @brief Classify the request before any hardware read or write.
 *  @param[in] obj Bound watchdog instance.
 *  @param[in] config Requested normal-mode profile.
 *  @param[in] maxReads Positive per-wait status read budget.
 *  @return NOT_STARTED means valid, with hardware still untouched; otherwise a rejection reason.
 */
static WdgDrv_StartResultType WdgDrv_CheckRequest(const WdgDrvType *obj,
    const WdgDrv_ConfigureType *config, uint32_t maxReads)
{
    if (obj == NULL || config == NULL || maxReads == 0U) {
        return WDGDRV_INVALID_ARGUMENT;
    }
    if (obj->reg == NULL) {
        return WDGDRV_INVALID_ARGUMENT;
    }
    if (config->timeoutValue == 0U || config->timeoutValue > 0xFFFFU) {
        return WDGDRV_INVALID_ARGUMENT;
    }
    if ((uint32_t)config->clkSource > WDGDRV_CLK_SRC_LPO1K) {
        return WDGDRV_INVALID_ARGUMENT;
    }
    if (config->enable != 1U || config->winEnable != 0U) {
        return WDGDRV_UNSUPPORTED_MODE;
    }
    if ((uint32_t)config->testMode > WDGDRV_TEST_MODE_USER || config->tstRstEn != 0U) {
        return WDGDRV_UNSUPPORTED_MODE;
    }
    if (config->tstRstFlg != 0U) {
        return WDGDRV_UNSUPPORTED_MODE;
    }
    if (config->prescalerEnable > 1U || config->updateEnable > 1U || config->intEnable > 1U) {
        return WDGDRV_INVALID_ARGUMENT;
    }
    if (config->stopModeEnable > 1U || config->debugModeEnable > 1U || config->flag > 1U) {
        return WDGDRV_INVALID_ARGUMENT;
    }
    return WDGDRV_NOT_STARTED;
}

WdgDrv_StartResultType WdgDrv_ConfigureChecked(WdgDrvType *obj,
    const WdgDrv_ConfigureType *config, uint32_t maxReads)
{
    const WdgDrv_StartResultType request = WdgDrv_CheckRequest(obj, config, maxReads);
    if (request != WDGDRV_NOT_STARTED) {
        return request;
    }

    /* Entry split after sync:
     * EN=1 -> verify accepted mode -> INHERITED (zero writes; no extra refresh)
     * EN=0 -> writable? -> program -> confirm RCS/CSD + mode -> CONFIGURED */
    WdgRegType *reg = obj->reg;
    if (!WdgDrv_WaitStatus(reg, WDG_CS_CSD_MASK, maxReads)) {
        return WDGDRV_SYNC_BEFORE_TIMEOUT;
    }
    if (WdgDrv_GetTestMode(obj) > WDGDRV_TEST_MODE_USER) {
        return WDGDRV_TEST_MODE_ACTIVE;
    }

    const uint32_t csBefore = WdgReg_GetCsVal(reg);
    if ((csBefore & WDG_CS_ULK_MASK) != 0U) {
        return WDGDRV_NOT_WRITABLE;
    }
    if ((csBefore & WDG_CS_EN_MASK) != 0U) {
        /* Adopt only an already accepted, matching profile; preserve its remaining time. */
        if ((csBefore & WDG_CS_RCS_MASK) == 0U) {
            return WDGDRV_PROFILE_MISMATCH;
        }
        if (!WdgDrv_MatchesRunProfile(obj, config)) {
            return WDGDRV_PROFILE_MISMATCH;
        }
        return WDGDRV_INHERITED;
    }
    if ((csBefore & WDG_CS_UPDATE_MASK) == 0U) {
        return WDGDRV_NOT_WRITABLE;
    }

    /* RM 22.2.3: 128 bus clocks for the writes; sync follows over 7-8 WDG clocks.
     * prepare -> mask IRQ -> CNT unlock, CS, TOVAL -> restore incoming PRIMASK
     *                                                   | poll without new mask */
    const uint32_t cs = WdgDrv_BuildCs(config);
    const uint32_t timeoutCounts = config->timeoutValue;
    const uint32_t savedPrimask = __get_PRIMASK();
    __disable_irq();
    WdgDrv_WriteConfig(reg, cs, timeoutCounts);
    __set_PRIMASK(savedPrimask);

    /* RCS confirms the first configuration since reset, not each rewrite. */
    if ((csBefore & WDG_CS_RCS_MASK) == 0U) {
        if (!WdgDrv_WaitStatus(reg, WDG_CS_RCS_MASK, maxReads)) {
            return WDGDRV_FIRST_CONFIG_TIMEOUT;
        }
    }
    if (!WdgDrv_WaitStatus(reg, WDG_CS_CSD_MASK, maxReads)) {
        return WDGDRV_SYNC_AFTER_TIMEOUT;
    }
    if (WdgReg_IsUnlocked(reg)) {
        return WDGDRV_PROFILE_MISMATCH;
    }
    if (!WdgDrv_MatchesRunProfile(obj, config)) {
        return WDGDRV_PROFILE_MISMATCH;
    }
    return WDGDRV_CONFIGURED;
}

void WdgDrv_Configure(WdgDrvType *obj, const WdgDrv_ConfigureType *userConfig)
{
    uint8_t enable = WdgReg_IsEnabled(obj->reg);
    uint8_t update = WdgReg_IsEnabledUpdate(obj->reg);
    uint8_t csd    = WdgReg_IsDoneConfigSync(obj->reg);

    if((enable == 0x0u) && (update == 0x01u) && (csd == 0x01u))
    {
        const uint32_t cs = WdgDrv_BuildCs(userConfig);
        WdgDrv_WriteConfig(obj->reg, cs, userConfig->timeoutValue);
        while(!WdgReg_IsSuccessConfig(obj->reg))
        {
            /* Wait until the reconfiguration successful */
        }
        while(!WdgReg_IsDoneConfigSync(obj->reg))
        {
            /* Wait until the synchronization of new configuration done */
        }
        if(userConfig->winEnable)
        {
            WdgReg_SetCntVal(obj->reg, WDGDRV_REFRESH_VALUE);
            WDGDRV_UNLOCK(obj->reg);
            obj->reg->WIN = userConfig->windowValue;
            while(!WdgReg_IsDoneConfigSync(obj->reg))
            {
                /* Wait until the synchronization of new configuration done */
            }
        }
    }
}

void WdgDrv_GetDefaultConfig(WdgDrv_ConfigureType *userConfig)
{
    userConfig->clkSource       = WDGDRV_CLK_SRC_LPO128K;
    userConfig->winEnable       = 0x0u;
    userConfig->flag            = WDGDRV_CLEAR_INT_FLAG_VALUE;
    userConfig->prescalerEnable = 0x0u;
    userConfig->enable          = 0x0u;
    userConfig->intEnable       = 0x0u;
    userConfig->updateEnable    = 0x1u;
    userConfig->debugModeEnable = 0x0u;
    userConfig->stopModeEnable  = 0x0u;
    userConfig->timeoutValue    = WDGDRV_TO_RESET_VALUE;
    userConfig->windowValue     = WDGDRV_WIN_RESET_VALUE;
    userConfig->testMode        = WDGDRV_TEST_MODE_DISABLED;
    userConfig->tstRstFlg       = WDGDRV_CLEAR_TST_FLAG_VALUE;
    userConfig->tstRstEn        = 0x0u;
}

void WdgDrv_GetCurrentConfig(const WdgDrvType *obj, WdgDrv_ConfigureType *userConfig)
{
    userConfig->clkSource       = (WdgDrv_ClkSrcType)WdgReg_GetClockSource(obj->reg);
    userConfig->winEnable       = WdgReg_IsEnabledWinMode(obj->reg);
    userConfig->flag            = WdgReg_GetInterruptFlag(obj->reg);
    userConfig->prescalerEnable = WdgReg_IsEnabledPrescaler(obj->reg);
    userConfig->enable          = WdgReg_IsEnabled(obj->reg);
    userConfig->intEnable       = WdgReg_IsEnabledInterrupt(obj->reg);
    userConfig->updateEnable    = WdgReg_IsEnabledUpdate(obj->reg);
    userConfig->debugModeEnable = WdgReg_IsEnabledDebugMode(obj->reg);
    userConfig->stopModeEnable  = WdgReg_IsEnabledStopMode(obj->reg);
    userConfig->timeoutValue    = WdgReg_GetToval(obj->reg);
    userConfig->windowValue     = WdgReg_GetWinVal(obj->reg);
    userConfig->testMode        = (WdgDrv_TestModeType)WdgReg_GetTestModeStatus(obj->reg);
    userConfig->tstRstFlg       = WdgReg_GetTesRstFlag(obj->reg);
    userConfig->tstRstEn        = WdgReg_IsEnabledTstRst(obj->reg);
}

void WdgDrv_Enable(WdgDrvType *obj)
{
    uint8_t update = WdgReg_IsEnabledUpdate(obj->reg);
    /* If allowed reconfigures WDG */
    if(update == 0x01u)
    {
        uint32_t csTmp = obj->reg->CS;
        csTmp &= ~(WDG_CS_EN_MASK);
        csTmp |= (((uint32_t)(((uint32_t)(true)) << WDG_CS_EN_SHIFT)) & WDG_CS_EN_MASK);
        WDGDRV_UNLOCK(obj->reg);
        obj->reg->CS = csTmp;
        while(WdgReg_IsUnlocked(obj->reg))
        {
            /* Wait until the unlock window closes */
        }
    }
}

void WdgDrv_Disable(WdgDrvType *obj)
{
    uint8_t update = WdgReg_IsEnabledUpdate(obj->reg);
    /* If allowed reconfigures WDG */
    if(update == 0x01u)
    {
        WDGDRV_UNLOCK(obj->reg);
        obj->reg->CS &= ~((uint32_t)WDG_CS_EN_MASK);
        /* reset timeout value for the WDG */
        obj->reg->TOVAL = WDGDRV_TO_RESET_VALUE;
        while(WdgReg_IsUnlocked(obj->reg))
        {
            /* Wait until the unlock window closes */
        }
        while(!WdgReg_IsDoneConfigSync(obj->reg))
        {
            /* Wait until the synchronization of new configuration done */
        }
    }
}

void WdgDrv_SetInt(WdgDrvType *obj, bool enable)
{
    uint8_t update = WdgReg_IsEnabledUpdate(obj->reg);
    /* If allowed reconfigures WDG */
    if(update == 0x01u)
    {
        uint32_t csTmp = obj->reg->CS;
        csTmp &= ~(WDG_CS_INTR_MASK);
        csTmp |= (((uint32_t)(((uint32_t)(enable)) << WDG_CS_INTR_SHIFT)) & WDG_CS_INTR_MASK);
        WDGDRV_UNLOCK(obj->reg);
        obj->reg->CS = csTmp;
        while(WdgReg_IsUnlocked(obj->reg))
        {
            /* Wait until the unlock window closes */
        }
    }
}

void WdgDrv_ClearIntFlag(WdgDrvType *obj)
{
    /* Clear interrupt flag of the WDG, W1C*/
    WDGDRV_UNLOCK(obj->reg);
    WdgReg_ClearInterruptFlag(obj->reg, WDGDRV_CLEAR_INT_FLAG_VALUE);
}

void WdgDrv_Refresh(WdgDrvType *obj)
{
    WdgReg_SetCntVal(obj->reg, WDGDRV_REFRESH_VALUE);
}

uint32_t WdgDrv_GetCnt(const WdgDrvType *obj)
{
    return WdgReg_GetCntVal(obj->reg);
}

void WdgDrv_SetWindow(WdgDrvType *obj, uint32_t winVal, bool enable)
{
    uint8_t update = WdgReg_IsEnabledUpdate(obj->reg);
    /* If allowed reconfigures WDG */
    if(update == 0x01u)
    {
        uint32_t csTmp = obj->reg->CS;
        csTmp &= ~(WDG_CS_WIN_MASK);
        csTmp |= (((uint32_t)(((uint32_t)(enable)) << WDG_CS_WIN_SHIFT)) & WDG_CS_WIN_MASK);
        WDGDRV_UNLOCK(obj->reg);
        obj->reg->CS = csTmp;
        /* Set window value for the WDG */
        obj->reg->WIN = winVal;
        while(WdgReg_IsUnlocked(obj->reg))
        {
            /* Wait until the unlock window closes */
        }
    }
}

void WdgDrv_SetStopMode(WdgDrvType *obj, bool enable)
{
    uint8_t update = WdgReg_IsEnabledUpdate(obj->reg);
    /* If allowed reconfigures WDG */
    if(update == 0x01u)
    {
        uint32_t csTmp = obj->reg->CS;
        csTmp &= ~(WDG_CS_STOP_MASK);
        csTmp |= (((uint32_t)(((uint32_t)(enable)) << WDG_CS_STOP_SHIFT)) & WDG_CS_STOP_MASK);
        WDGDRV_UNLOCK(obj->reg);
        /* Set stop mode */
        obj->reg->CS = csTmp;
        while(WdgReg_IsUnlocked(obj->reg))
        {
            /* Wait until the unlock window closes */
        }
    }
}

void WdgDrv_SetTimeout(WdgDrvType *obj, uint32_t toval)
{
    uint8_t update = WdgReg_IsEnabledUpdate(obj->reg);
    /* If allowed reconfigures WDG */
    if(update == 0x01u)
    {
        WDGDRV_UNLOCK(obj->reg);
        /* Set timeout value for the WDG */
        WdgReg_SetToval(obj->reg, toval);
        while(WdgReg_IsUnlocked(obj->reg))
        {
            /* Wait until the unlock window closes */
        }
    }
}

void WdgDrv_SetTestMode(WdgDrvType *obj, WdgDrv_TestModeType type)
{
    uint8_t update = WdgReg_IsEnabledUpdate(obj->reg);
    /* If allowed reconfigures WDG */
    if(update == 0x01u)
    {
        uint32_t csTmp = obj->reg->CS;
        csTmp &= ~(WDG_TST_MASK | WDG_CS_EN_MASK);
        csTmp |= (((uint32_t)(((uint32_t)(type)) << WDG_TST_SHIFT)) & WDG_TST_MASK);
        csTmp |= (((uint32_t)(((uint32_t)(1)) << WDG_CS_EN_SHIFT)) & WDG_CS_EN_MASK);
        WDGDRV_UNLOCK(obj->reg);
        /* Set test mode */
        obj->reg->CS = csTmp;
        while(WdgReg_IsUnlocked(obj->reg))
        {
            /* Wait until the unlock window closes */
        }
    }
}

WdgDrv_TestModeType WdgDrv_GetTestMode(const WdgDrvType *obj)
{
    /* Get test mode configuration type */
    uint8_t testModeType = WdgReg_GetTestModeStatus(obj->reg);
    /* Gets test mode */
    return ((WdgDrv_TestModeType)testModeType);
}
