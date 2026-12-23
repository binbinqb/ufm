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

#include <stddef.h>
#include <string.h>

#include "flash_drv.h"
#include "ftfc_reg.h"
#include "../CVM014x_features.h"

/*******************************************************************************
 * the defines
 ******************************************************************************/

/*******************************************************************************
 * the typedefs
 ******************************************************************************/

/*******************************************************************************
 * the globals
 ******************************************************************************/

/*******************************************************************************
 * the functions
 ******************************************************************************/

static void            FlashDrv_ClearCommandState(FlashDrvType *obj);
static FlashDrv_Status FlashDrv_CommandSequence(FlashDrvType *obj);

void FlashDrv_Init(FlashDrvType *obj, struct _FtfcRegType_ *reg)
{
    obj->reg        = reg;
    obj->eeevld     = FlashDrv_GetEeeEn(obj);
    obj->pflashbase = 0x0;
    obj->pflashsize = FEATURE_PFLASH_SIZE;
    obj->dflashbase = 0x10020000 - FEATURE_DFLASH_SIZE;
    if(obj->eeevld)
    {
        obj->dflashsize = FEATURE_DFLASH_SIZE;
    }
    else
    {
        obj->dflashsize = FEATURE_DFLASH_SIZE + 0x20000; /* No extra dflash occupied if EEEPROM not available */
    }
}

void FlashDrv_GetConfig(const FlashDrvType  *obj,
                        FlashDrv_ConfigType *userconfig)
{
    userconfig->pflashbase = obj->pflashbase;
    userconfig->pflashsize = obj->pflashsize;
    userconfig->dflashbase = obj->dflashbase;
    userconfig->dflashsize = obj->dflashsize;
    userconfig->eeevld     = obj->eeevld;
    userconfig->callback   = obj->callback;
}

void FlashDrv_GetDefaultConfig(FlashDrv_ConfigType *userconfig)
{
    userconfig->eeevld     = false;
    userconfig->callback   = NULL;
    userconfig->pflashbase = 0x0;
    userconfig->pflashsize = FEATURE_PFLASH_SIZE;
    userconfig->dflashbase = 0x10020000 - FEATURE_DFLASH_SIZE;
    userconfig->dflashsize = FEATURE_DFLASH_SIZE + 0x20000; /* No extra dflash occupied if EEEPROM not available */
}

void FlashDrv_Configure(FlashDrvType              *obj,
                        const FlashDrv_ConfigType *userconfig)
{
    /* Only callback function is configurable. Other paramaters shoud NOT be changed */
    obj->callback = userconfig->callback;
}

static void FlashDrv_ClearCommandState(FlashDrvType *obj)
{
    FtfcReg_SetFstatProtViolF(obj->reg, 1);
    FtfcReg_SetFstatAccErrF(obj->reg, 1);
    FtfcReg_SetFstatRdColF(obj->reg, 1);
    FtfcReg_SetFstatFtfcSecF(obj->reg, 1);
    FtfcReg_SetFstatFtfcDedF(obj->reg, 1);
    FtfcReg_SetFstatAhbSecF(obj->reg, 1);
    FtfcReg_SetFstatAhbDedF(obj->reg, 1);
}

/* UFM checked DFlash extension, binbina <qingbinjia@qq.com>.
 * One physical FTFC, one foreground caller (no ISR or callback submissions).
 * Do not clear quarantine in FlashDrv_Init: late CCIF is not a new ownership grant.
 */
#ifndef FLASHDRV_CHECKED_POLL_LIMIT
/* A finite count of MMIO reads, NOT microseconds. Validate on the product clock. */
#define FLASHDRV_CHECKED_POLL_LIMIT (1000000UL)
#endif
#if FLASHDRV_CHECKED_POLL_LIMIT < 1 || FLASHDRV_CHECKED_POLL_LIMIT > 0xffffffffUL
#error Invalid checked FTFC polling budget
#endif
enum { DFLASH_READY, DFLASH_IN_FLIGHT, DFLASH_QUARANTINED };
/* Written by the foreground, read also by the legacy completion ISR. */
static volatile uint8_t dflash_owner;
static uint32_t timed_out_addr;
static uint8_t timed_out_opcode;

bool FlashDrv_ObserveDFlashTimeout(const FlashDrvType *obj, FlashDrv_DFlashTimeout *observation)
{
    if (dflash_owner != DFLASH_QUARANTINED || obj == NULL || obj->reg == NULL || observation == NULL) {
        return false;
    }
    uint32_t status = FtfcReg_ReadFstat(obj->reg);
    observation->address = timed_out_addr;
    observation->opcode = timed_out_opcode;
    observation->status = status;
    observation->suspended = FtfcReg_GetFcnfgErsSus(obj->reg) != 0U;
    observation->complete = (status & FTFC_FSTAT_CCIF_MASK) != 0U &&
        (status & FTFC_FSTAT_FL_DONE_MASK) != 0U &&
        (status & FTFC_FSTAT_FL_ERRF_MASK) == 0U && !observation->suspended;
    return true;
}

static bool FlashDrv_CommandReady(FlashDrvType *obj)
{
    if (dflash_owner != DFLASH_READY) {
        return false;
    }
    return FtfcReg_GetFstatCcif(obj->reg) != 0U;
}

static FlashDrv_DFlashResult FlashDrv_DFlashErrors(uint32_t status)
{
    if ((status & FTFC_FSTAT_ACCERR_MASK) != 0U) {
        return FLASHDRV_DF_ACCESS;
    }
    if ((status & FTFC_FSTAT_PVIOL_MASK) != 0U) {
        return FLASHDRV_DF_PROTECTED;
    }
    if ((status & (FTFC_FSTAT_FTFC_DEDF_MASK | FTFC_FSTAT_AHB_DEDF_MASK)) != 0U) {
        return FLASHDRV_DF_ECC_UNCORRECTABLE;
    }
    if ((status & (FTFC_FSTAT_FTFC_SECF_MASK | FTFC_FSTAT_AHB_SECF_MASK)) != 0U) {
        return FLASHDRV_DF_ECC_CORRECTED;
    }
    if ((status & (FTFC_FSTAT_FL_ERRF_MASK | FTFC_FSTAT_RDCOLERR_MASK | FTFC_FSTAT_RSPERR_MASK)) != 0U) {
        return FLASHDRV_DF_IO;
    }
    return FLASHDRV_DF_OK;
}

/* Check sticky evidence both before configuring FCCOB and just before launch. */
static FlashDrv_DFlashResult FlashDrv_DFlashGate(const FlashDrvType *obj, uint32_t prior)
{
    if (FtfcReg_GetFcnfgCcifIE(obj->reg) != 0U || FtfcReg_GetFcnfgErsSus(obj->reg) != 0U) {
        return FLASHDRV_DF_BUSY;
    }
    if ((prior & FTFC_FSTAT_FL_ERRF_MASK) != 0U) {
        return FLASHDRV_DF_IO;
    }
    if ((prior & FTFC_FSTAT_FL_DONE_MASK) == 0U) {
        return FLASHDRV_DF_BUSY;
    }
    if ((prior & FTFC_FSTAT_CCIF_MASK) == 0U) {
        return FLASHDRV_DF_BUSY;
    }
    if ((prior & (FTFC_FSTAT_FTFC_DEDF_MASK | FTFC_FSTAT_AHB_DEDF_MASK)) != 0U) {
        return FLASHDRV_DF_PRIOR_ECC_UNCORRECTABLE;
    }
    if ((prior & (FTFC_FSTAT_FTFC_SECF_MASK | FTFC_FSTAT_AHB_SECF_MASK)) != 0U) {
        return FLASHDRV_DF_PRIOR_ECC_CORRECTED;
    }
    if ((prior & (FTFC_FSTAT_RSPERR_MASK | FTFC_FSTAT_RDCOLERR_MASK)) != 0U) {
        return FLASHDRV_DF_IO;
    }
    if (obj->eeevld || (prior & FTFC_FSTAT_EEEVLD_MASK) != 0U) {
        return FLASHDRV_DF_ACCESS;
    }
    return FLASHDRV_DF_OK;
}

/* Prepare only after checking all preconditions. A blocked request never touches FCCOB or W1C. */
static FlashDrv_DFlashResult FlashDrv_DFlashPrepare(FlashDrvType *obj, uint32_t addr,
    uint32_t bytes, FlashDrv_Opcmd_t opcode)
{
    uint32_t offset;
    if (obj == NULL || obj->reg == NULL || bytes == 0U) {
        return FLASHDRV_DF_INVALID;
    }
    if (obj->dflashbase != 0x10020000UL - FEATURE_DFLASH_SIZE) {
        return FLASHDRV_DF_INVALID;
    }
    if (addr < obj->dflashbase || (addr % FLASHDRV_PHRASE_SIZE) != 0U) {
        return FLASHDRV_DF_INVALID;
    }
    offset = addr - obj->dflashbase;
    if (offset >= FEATURE_DFLASH_SIZE || bytes > FEATURE_DFLASH_SIZE - offset) {
        return FLASHDRV_DF_INVALID;
    }
    if (offset >= obj->dflashsize || bytes > obj->dflashsize - offset) {
        return FLASHDRV_DF_INVALID;
    }
    if (dflash_owner == DFLASH_QUARANTINED) {
        return FLASHDRV_DF_QUARANTINED;
    }
    if (dflash_owner == DFLASH_IN_FLIGHT) {
        return FLASHDRV_DF_BUSY;
    }
    uint32_t prior = FtfcReg_ReadFstat(obj->reg);
    FlashDrv_DFlashResult result = FlashDrv_DFlashGate(obj, prior);
    if (result != FLASHDRV_DF_OK) {
        return result;
    }
    /* RM 32.3.4.1: only these two command-owned sticky bits must be cleared before launch.
     * Never acknowledge asynchronous ECC or bus error flags on behalf of another master. */
    if ((prior & FTFC_FSTAT_ACCERR_MASK) != 0U) {
        FtfcReg_SetFstatAccErrF(obj->reg, 1U);
    }
    if ((prior & FTFC_FSTAT_PVIOL_MASK) != 0U) {
        FtfcReg_SetFstatProtViolF(obj->reg, 1U);
    }
    FtfcReg_SetFccob(obj->reg, 0U, (uint8_t)opcode);
    FtfcReg_SetFccob(obj->reg, 1U, FCCOBADDRLOW(addr));
    FtfcReg_SetFccob(obj->reg, 2U, FCCOBADDRMDLOW(addr));
    FtfcReg_SetFccob(obj->reg, 3U, FCCOBADDRMDHIG(addr));
    FtfcReg_SetFccob(obj->reg, 4U, FCCOBADDRHIG(addr));
    return FLASHDRV_DF_OK;
}

static FlashDrv_DFlashResult FlashDrv_DFlashRun(FlashDrvType *obj,
    uint32_t addr, FlashDrv_Opcmd_t opcode, bool ecc_probe)
{
    uint32_t remaining = FLASHDRV_CHECKED_POLL_LIMIT;
    uint32_t before_launch = FtfcReg_ReadFstat(obj->reg);
    FlashDrv_DFlashResult gate = FlashDrv_DFlashGate(obj, before_launch);
    if (gate != FLASHDRV_DF_OK) {
        return gate;
    }
    /* Verify the command-owned W1C actually took effect. An old MGSTAT0 is not a new result. */
    gate = FlashDrv_DFlashErrors(before_launch);
    if (gate != FLASHDRV_DF_OK) {
        return gate;
    }
    dflash_owner = DFLASH_IN_FLIGHT;
    FtfcReg_SetFstatCcif(obj->reg, 1U);
    while (remaining > 0U) {
        if (FtfcReg_GetFstatCcif(obj->reg) != 0U) {
            const uint32_t status = FtfcReg_ReadFstat(obj->reg);
            /* A suspended erase also asserts CCIF. Do not resume or report it as complete. */
            if (FtfcReg_GetFcnfgErsSus(obj->reg) != 0U ||
                (status & (FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_FL_ERRF_MASK)) != FTFC_FSTAT_FL_DONE_MASK) {
                break;
            }
            dflash_owner = DFLASH_READY;
            FlashDrv_DFlashResult result = FlashDrv_DFlashErrors(status);
            if (result != FLASHDRV_DF_OK || (status & FTFC_FSTAT_MGSTAT0_MASK) == 0U) {
                return result;
            }
            if (opcode == FLASHDRV_OPCMD_SCTRD1S) {
                return FLASHDRV_DF_NOT_BLANK;
            }
            /* PRSCHK against FF is an ECC preflight, not a comparison with requested data. */
            if (opcode == FLASHDRV_OPCMD_PRSCHK && ecc_probe) {
                return FLASHDRV_DF_OK;
            }
            return FLASHDRV_DF_VERIFY;
        }
        --remaining;
    }
    timed_out_addr = addr;
    timed_out_opcode = (uint8_t)opcode;
    dflash_owner = DFLASH_QUARANTINED;
    return FLASHDRV_DF_OUTCOME_UNKNOWN;
}

FlashDrv_DFlashResult FlashDrv_DFlashSectionChecked(FlashDrvType *obj,
    FlashDrv_DFlashOperation operation, uint32_t addr, uint32_t bytes)
{
    FlashDrv_Opcmd_t opcode;
    uint8_t parameter;
    FlashDrv_DFlashResult result;
    if (operation == FLASHDRV_DF_PROBE) {
        if (bytes == 0U || bytes % FLASHDRV_PHRASE_SIZE != 0U ||
            bytes > FLASHDRV_DFLASH_SECTOR_SIZE - (addr % FLASHDRV_DFLASH_SECTOR_SIZE)) {
            return FLASHDRV_DF_INVALID;
        }
        opcode = FLASHDRV_OPCMD_SCTRD1S;
        parameter = (uint8_t)(bytes / FLASHDRV_PHRASE_SIZE - 1U);
    } else if (operation == FLASHDRV_DF_ERASE_SECTOR) {
        if (bytes != FLASHDRV_DFLASH_SECTOR_SIZE || addr % FLASHDRV_DFLASH_SECTOR_SIZE != 0U) {
            return FLASHDRV_DF_INVALID;
        }
        opcode = FLASHDRV_OPCMD_SCTERS;
        parameter = (uint8_t)FLASHDRV_SCTERS_RETRY;
    } else {
        return FLASHDRV_DF_INVALID;
    }
    result = FlashDrv_DFlashPrepare(obj, addr, bytes, opcode);
    if (result != FLASHDRV_DF_OK) {
        return result;
    }
    FtfcReg_SetFccob(obj->reg, 5U, parameter);
    return FlashDrv_DFlashRun(obj, addr, opcode, false);
}

static FlashDrv_DFlashResult FlashDrv_DFlashCompare(FlashDrvType *obj, uint32_t addr,
    const uint8_t *expected)
{
    FlashDrv_DFlashResult result = FlashDrv_DFlashPrepare(obj, addr,
        FLASHDRV_PHRASE_SIZE, FLASHDRV_OPCMD_PRSCHK);
    if (result != FLASHDRV_DF_OK) {
        return result;
    }
    for (uint8_t i = 0; i < FLASHDRV_PHRASE_SIZE; ++i) {
        uint8_t value = 0xffU;
        if (expected != NULL) {
            value = expected[i];
        }
        FtfcReg_SetFccob(obj->reg, (uint8_t)(5U + i), value);
    }
    return FlashDrv_DFlashRun(obj, addr, FLASHDRV_OPCMD_PRSCHK, expected == NULL);
}

FlashDrv_DFlashResult FlashDrv_DFlashReadChecked(FlashDrvType *obj,
    uint32_t addr, uint8_t data[FLASHDRV_PHRASE_SIZE])
{
    FlashDrv_DFlashResult result;
    if (data == NULL) {
        return FLASHDRV_DF_INVALID;
    }
    result = FlashDrv_DFlashCompare(obj, addr, NULL);
    if (result != FLASHDRV_DF_OK) {
        return result;
    }
    /* One 8-byte phrase, two aligned 32-bit AHB reads. Observe AHB faults before the next W1C. */
    const volatile uint32_t *source = (const volatile uint32_t *)(uintptr_t)addr;
    uint32_t words[FLASHDRV_PHRASE_SIZE / sizeof(uint32_t)];
    words[0] = source[0];
    words[1] = source[1];
    result = FlashDrv_DFlashErrors(FtfcReg_ReadFstat(obj->reg));
    if (result != FLASHDRV_DF_OK) {
        return result;
    }
    memcpy(data, words, sizeof(words));
    return FlashDrv_DFlashCompare(obj, addr, data);
}

FlashDrv_DFlashResult FlashDrv_DFlashProgramChecked(FlashDrvType *obj,
    uint32_t addr, const uint8_t data[FLASHDRV_PHRASE_SIZE])
{
    FlashDrv_DFlashResult result;
    if (data == NULL) {
        return FLASHDRV_DF_INVALID;
    }
    result = FlashDrv_DFlashPrepare(obj, addr, FLASHDRV_PHRASE_SIZE, FLASHDRV_OPCMD_PRSPGM);
    if (result != FLASHDRV_DF_OK) {
        return result;
    }
    FtfcReg_SetFccob(obj->reg, 5U, 1U);
    for (uint8_t i = 0; i < FLASHDRV_PHRASE_SIZE; ++i) {
        FtfcReg_SetFccob(obj->reg, (uint8_t)(6U + i), data[i]);
    }
    result = FlashDrv_DFlashRun(obj, addr, FLASHDRV_OPCMD_PRSPGM, false);
    if (result != FLASHDRV_DF_OK) {
        return result;
    }
    return FlashDrv_DFlashCompare(obj, addr, data);
}

static FlashDrv_Status FlashDrv_CommandSequence(FlashDrvType *obj)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;

    FtfcReg_SetFstatCcif(obj->reg, 1);

    while(0U == FtfcReg_GetFstatCcif(obj->reg))
    {
    }

    if(FtfcReg_GetFstatAccErrF(obj->reg) || FtfcReg_GetFstatProtViolF(obj->reg) || FtfcReg_GetFstatMgStat(obj->reg))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    return ret;
}

FlashDrv_Status FlashDrv_Read1sBlock(FlashDrvType *obj, uint32_t *destaddr)
{
    FlashDrv_Status ret  = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest = (uint32_t)destaddr;

    dest = ALIGNED(dest, (uint32_t)8);

    if((dest >= (obj->pflashbase + obj->pflashsize) && dest < obj->dflashbase) || (obj->dflashsize > 0 && dest >= (obj->dflashbase + obj->dflashsize)) || (dest >= obj->dflashbase && obj->eeevld))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_BLKRD1S);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            FtfcReg_SetFccob(obj->reg, 5, 0);

            ret = FlashDrv_CommandSequence(obj);
        }
    }

    return ret;
}

FlashDrv_Status FlashDrv_Read1sSection(FlashDrvType *obj, uint32_t *destaddr, uint32_t rdsize)
{
    FlashDrv_Status ret   = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest  = (uint32_t)destaddr;
    uint32_t        sctsz = 1024;

    if(!IS_ALIGNED(dest, 8) || !IS_ALIGNED(rdsize, 8))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }
    if(dest < (obj->pflashbase + obj->pflashsize))
    {
        sctsz = FLASHDRV_PFLASH_SECTOR_SIZE;
    }
    else if(dest >= obj->dflashbase && dest < (obj->dflashbase + obj->dflashsize))
    {
        sctsz = FLASHDRV_DFLASH_SECTOR_SIZE;
    }
    else
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ALIGNED(dest + rdsize - 1, sctsz) > ALIGNED(dest, sctsz))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_SCTRD1S);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            FtfcReg_SetFccob(obj->reg, 5, (uint8_t)((rdsize / FLASHDRV_PHRASE_SIZE) - 1));

            ret = FlashDrv_CommandSequence(obj);
        }
    }

    return ret;
}

FlashDrv_Status FlashDrv_CheckPhrase(FlashDrvType *obj, uint32_t *destaddr, uint8_t *expdata)
{
    FlashDrv_Status ret  = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest = (uint32_t)destaddr;
    uint32_t        i    = 0;

    if(!IS_ALIGNED(dest, 8))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if((dest >= (obj->pflashbase + obj->pflashsize) && dest < obj->dflashbase) || (dest >= (obj->dflashbase + obj->dflashsize)))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(expdata == NULL)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_PRSCHK);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            for(i = 0; i < FLASHDRV_PHRASE_SIZE; i++)
            {
                FtfcReg_SetFccob(obj->reg, (uint8_t)(5 + i), expdata[i]);
            }
            ret = FlashDrv_CommandSequence(obj);
            ret |= ((FtfcReg_GetFstatFtfcSecF(obj->reg) | FtfcReg_GetFstatFtfcDedF(obj->reg)) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
        }
    }
    return ret;
}

FlashDrv_Status FlashDrv_CheckEccState(FlashDrvType *obj, uint32_t *destaddr)
{
    FlashDrv_Status ret  = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest = (uint32_t)destaddr;
    uint32_t        i    = 0;

    if(!IS_ALIGNED(dest, 8))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if((dest >= (obj->pflashbase + obj->pflashsize) && dest < obj->dflashbase) || (dest >= (obj->dflashbase + obj->dflashsize)))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_PRSCHK);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));

            for(i = 0; i < FLASHDRV_PHRASE_SIZE; i++)
            {
                FtfcReg_SetFccob(obj->reg, 5 + i, 0xFF);
            }
            FlashDrv_CommandSequence(obj);
            ret = (FtfcReg_GetFstatFtfcSecF(obj->reg) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
            ret |= (FtfcReg_GetFstatFtfcDedF(obj->reg) == 1) ? FLASHDRV_STATUS_ERROR : FLASHDRV_STATUS_SUCCESS;
        }
    }
    return ret;
}

FlashDrv_Status FlashDrv_ProgramPhrase(FlashDrvType *obj, uint32_t *destaddr, uint8_t *expdata, bool hweccen)
{
    FlashDrv_Status ret  = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest = (uint32_t)destaddr;
    uint32_t        i    = 0;

    if(!IS_ALIGNED(dest, 8))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if((dest >= (obj->pflashbase + obj->pflashsize) && dest < obj->dflashbase) || (dest >= (obj->dflashbase + obj->dflashsize)))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(expdata == NULL)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_PRSPGM);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            FtfcReg_SetFccob(obj->reg, 5, (hweccen ? 1 : 0));
            for(i = 0; i < FLASHDRV_PHRASE_SIZE; i++)
            {
                FtfcReg_SetFccob(obj->reg, (uint8_t)(6 + i), expdata[i]);
            }
            if(!hweccen)
            {
                FtfcReg_SetFccob(obj->reg, 14, expdata[8]);
            }

            ret = FlashDrv_CommandSequence(obj);
            ret |= ((FtfcReg_GetFstatFtfcSecF(obj->reg) | FtfcReg_GetFstatFtfcDedF(obj->reg)) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
        }
    }
    return ret;
}

FlashDrv_Status FlashDrv_EraseBlock(FlashDrvType *obj, uint32_t *destaddr, FlashDrv_SectorErase_t erasetype)
{
    FlashDrv_Status ret  = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest = (uint32_t)destaddr;

    dest = ALIGNED(dest, (uint32_t)8);

    if((dest >= (obj->pflashbase + obj->pflashsize) && dest < obj->dflashbase) || (obj->dflashsize > 0 && dest >= (obj->dflashbase + obj->dflashsize)) || (dest >= obj->dflashbase && obj->eeevld))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_BLKERS);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            FtfcReg_SetFccob(obj->reg, 5, erasetype);

            ret = FlashDrv_CommandSequence(obj);
        }
    }

    return ret;
}

FlashDrv_Status FlashDrv_EraseSector(FlashDrvType *obj, uint32_t *destaddr, FlashDrv_SectorErase_t erasetype)
{
    FlashDrv_Status ret  = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest = (uint32_t)destaddr;

    dest = ALIGNED(dest, (uint32_t)8);

    if((dest >= (obj->pflashbase + obj->pflashsize) && dest < obj->dflashbase) || (dest >= (obj->dflashbase + obj->dflashsize)))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_SCTERS);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            FtfcReg_SetFccob(obj->reg, 5, erasetype);

            ret = FlashDrv_CommandSequence(obj);
        }
    }

    return ret;
}

FlashDrv_Status FlashDrv_ProgramSection(FlashDrvType *obj, uint32_t *destaddr, uint32_t len, uint8_t *databuf)
{
    FlashDrv_Status ret   = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest  = (uint32_t)destaddr;
    uint32_t        sctsz = 1024, i = 0, offset = 0;
    bool            eeeramrdy = false;
    uint8_t        *pfastram, *pdata;

    if (dflash_owner != DFLASH_READY) {
        return FLASHDRV_STATUS_BUSY;
    }
    if(!IS_ALIGNED(dest, 256) || !IS_ALIGNED(len, 256))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(dest < (obj->pflashbase + obj->pflashsize))
    {
        sctsz = FLASHDRV_PFLASH_SECTOR_SIZE;
    }
    else if(dest >= obj->dflashbase && dest < (obj->dflashbase + obj->dflashsize))
    {
        sctsz = FLASHDRV_DFLASH_SECTOR_SIZE;
    }
    else
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ALIGNED(dest + len - 1, sctsz) > ALIGNED(dest, sctsz))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    eeeramrdy = (FtfcReg_GetFstatEeeRamRdy(obj->reg) == 1);

    if(eeeramrdy)
    {
        FlashDrv_SetFlexRam(obj, false);
    }

    offset   = dest & (sctsz - 1);
    pfastram = (uint8_t *)(FLASHDRV_FLEXRAM_ADDR + offset);
    pdata    = databuf;
    for(i = 0; i < len; i++)
    {
        *pfastram = *pdata;
        pfastram++;
        pdata++;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_SCTPGM);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            FtfcReg_SetFccob(obj->reg, 5, (uint8_t)((len / FLASHDRV_PHRASE_SIZE) - 1));

            ret = FlashDrv_CommandSequence(obj);
            ret |= ((FtfcReg_GetFstatFtfcSecF(obj->reg) | FtfcReg_GetFstatFtfcDedF(obj->reg)) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
        }
    }
    if(eeeramrdy)
    {
        FlashDrv_SetFlexRam(obj, true);
    }

    return ret;
}

FlashDrv_Status FlashDrv_ProgramSectionFast(FlashDrvType *obj, uint32_t *destaddr, uint32_t len)
{
    FlashDrv_Status ret      = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest     = (uint32_t)destaddr;
    uint32_t        sctsz    = 1024;
    bool            eeeramrdy = false;

    if(!IS_ALIGNED(dest, 256) || !IS_ALIGNED(len, 256))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(dest < (obj->pflashbase + obj->pflashsize))
    {
        sctsz = FLASHDRV_PFLASH_SECTOR_SIZE;
    }
    else if(dest >= obj->dflashbase && dest < (obj->dflashbase + obj->dflashsize))
    {
        sctsz = FLASHDRV_DFLASH_SECTOR_SIZE;
    }
    else
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ALIGNED(dest + len - 1, sctsz) > ALIGNED(dest, sctsz))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    eeeramrdy = (FtfcReg_GetFstatEeeRamRdy(obj->reg) == 1);

    if(eeeramrdy)
    {
        FlashDrv_SetFlexRam(obj, false);
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_SCTPGM);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            FtfcReg_SetFccob(obj->reg, 5, (uint8_t)((len / FLASHDRV_PHRASE_SIZE) - 1));

            ret = FlashDrv_CommandSequence(obj);
            ret |= ((FtfcReg_GetFstatFtfcSecF(obj->reg) | FtfcReg_GetFstatFtfcDedF(obj->reg)) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
        }
    }
    if(eeeramrdy)
    {
        FlashDrv_SetFlexRam(obj, true);
    }

    return ret;
}

FlashDrv_Status FlashDrv_Read1sAllBlock(FlashDrvType *obj)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    if(!FlashDrv_CommandReady(obj))
    {
        ret = FLASHDRV_STATUS_BUSY;
    }
    else
    {
        FlashDrv_ClearCommandState(obj);
        FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_ALBLKRD1S);
        FtfcReg_SetFccob(obj->reg, 1, 0);

        ret = FlashDrv_CommandSequence(obj);
    }
    return ret;
}

FlashDrv_Status FlashDrv_ReadInfoRegion(FlashDrvType         *obj,
                                        FlashDrv_InfoRegion_t regionid,
                                        uint32_t              phraseid,
                                        uint8_t              *databuf)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    uint32_t        i   = 0;

    if(regionid <= FLASHDRV_INFORG1 && phraseid >= 256)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }
    else if(regionid == FLASHDRV_INFORG2 && phraseid >= 128)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(databuf == NULL)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_RDINFORG);
            FtfcReg_SetFccob(obj->reg, 1, (uint8_t)phraseid);
            FtfcReg_SetFccob(obj->reg, 2, regionid);

            ret = FlashDrv_CommandSequence(obj);
        }
    }
    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        for(i = 0; i < FLASHDRV_PHRASE_SIZE; i++)
        {
            databuf[i] = FtfcReg_GetFccob(obj->reg, (uint8_t)(7 + i));
        }
    }
    ret |= (FtfcReg_GetFstatFtfcSecF(obj->reg) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
    ret |= (FtfcReg_GetFstatFtfcDedF(obj->reg) == 1) ? FLASHDRV_STATUS_ERROR : FLASHDRV_STATUS_SUCCESS;
    return ret;
}

FlashDrv_Status FlashDrv_ProgramInfoRegion(FlashDrvType         *obj,
                                           FlashDrv_InfoRegion_t regionid,
                                           uint32_t              phraseid,
                                           uint8_t              *databuf)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    uint32_t        i   = 0;

    if(regionid <= FLASHDRV_INFORG1 && phraseid >= 256)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }
    else if(regionid == FLASHDRV_INFORG2 && phraseid >= 128)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(databuf == NULL)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_PGMINFORG);
            FtfcReg_SetFccob(obj->reg, 1, (uint8_t)phraseid);
            FtfcReg_SetFccob(obj->reg, 2, regionid);

            for(i = 0; i < FLASHDRV_PHRASE_SIZE; i++)
            {
                FtfcReg_SetFccob(obj->reg, (uint8_t)(4 + i), databuf[i]);
            }

            ret = FlashDrv_CommandSequence(obj);
            ret |= ((FtfcReg_GetFstatFtfcSecF(obj->reg) | FtfcReg_GetFstatFtfcDedF(obj->reg)) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
        }
    }

    return ret;
}

FlashDrv_Status FlashDrv_EraseAllBlock(FlashDrvType *obj)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    if(!FlashDrv_CommandReady(obj))
    {
        ret = FLASHDRV_STATUS_BUSY;
    }
    else
    {
        FlashDrv_ClearCommandState(obj);
        FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_ALBLKERS);
        FtfcReg_SetFccob(obj->reg, 1, 0);

        ret = FlashDrv_CommandSequence(obj);
    }
    return ret;
}

FlashDrv_Status FlashDrv_EraseAllBlockUnsecure(FlashDrvType *obj)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    if(!FlashDrv_CommandReady(obj))
    {
        ret = FLASHDRV_STATUS_BUSY;
    }
    else
    {
        FlashDrv_ClearCommandState(obj);
        FtfcReg_SetFccob(obj->reg, 0, (uint8_t)FLASHDRV_OPCMD_ALBLKUERS);
        FtfcReg_SetFccob(obj->reg, 1, 0);

        ret = FlashDrv_CommandSequence(obj);
    }
    return ret;
}

FlashDrv_Status FlashDrv_EraseCseSector(FlashDrvType          *obj,
                                        FlashDrv_SectorErase_t erasetype)
{
    FlashDrv_Status ret  = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest = (uint32_t)FLASHDRV_KEYSECTOR_ADDR;

    dest = ALIGNED(dest, (uint32_t)8);

    FtfcReg_SetCseBk(obj->reg, 0x43534543);

    if(!FlashDrv_CommandReady(obj))
    {
        ret = FLASHDRV_STATUS_BUSY;
    }
    else
    {
        FlashDrv_ClearCommandState(obj);
        FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_CSE_SCTERS);
        FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
        FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
        FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
        FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
        FtfcReg_SetFccob(obj->reg, 5, erasetype);

        ret = FlashDrv_CommandSequence(obj);
    }

    FtfcReg_SetCseBk(obj->reg, 0x0);

    return ret;
}

FlashDrv_Status FlashDrv_ProgramCseSection(FlashDrvType *obj,
                                           uint32_t     *destaddr,
                                           uint32_t      len)
{
    FlashDrv_Status ret  = FLASHDRV_STATUS_SUCCESS;
    uint32_t        dest = (uint32_t)destaddr;

    if(!IS_ALIGNED(dest, 16) || !IS_ALIGNED(len, 16))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }
    if(ALIGNED(dest + len - 1, FLASHDRV_KEY_SECTOR_SIZE) > ALIGNED(dest, FLASHDRV_KEY_SECTOR_SIZE))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if((dest < (uint32_t)FLASHDRV_KEYSECTOR_ADDR) || (dest >= (uint32_t)(FLASHDRV_KEYSECTOR_ADDR + FLASHDRV_KEY_SECTOR_SIZE)))
    {
        ret = FLASHDRV_STATUS_ERROR;
    }
    FtfcReg_SetCseBk(obj->reg, 0x43534543);
    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_CSE_SCTPGM);
            FtfcReg_SetFccob(obj->reg, 1, FCCOBADDRLOW(dest));
            FtfcReg_SetFccob(obj->reg, 2, FCCOBADDRMDLOW(dest));
            FtfcReg_SetFccob(obj->reg, 3, FCCOBADDRMDHIG(dest));
            FtfcReg_SetFccob(obj->reg, 4, FCCOBADDRHIG(dest));
            FtfcReg_SetFccob(obj->reg, 5, (uint8_t)((len / FLASHDRV_PHRASE_SIZE) - 1));

            ret = FlashDrv_CommandSequence(obj);
            ret |= ((FtfcReg_GetFstatFtfcSecF(obj->reg) | FtfcReg_GetFstatFtfcDedF(obj->reg)) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
        }
    }
    FtfcReg_SetCseBk(obj->reg, 0x0);
    return ret;
}

FlashDrv_Status FlashDrv_VerifyUserKey(FlashDrvType *obj, uint8_t *expdata)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    uint32_t        i   = 0;

    if(expdata == NULL)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret == FLASHDRV_STATUS_SUCCESS)
    {
        if(!FlashDrv_CommandReady(obj))
        {
            ret = FLASHDRV_STATUS_BUSY;
        }
        else
        {
            FlashDrv_ClearCommandState(obj);
            FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_VRFYKEY);

            for(i = 0; i < FLASHDRV_PHRASE_SIZE; i++)
            {
                FtfcReg_SetFccob(obj->reg, (uint8_t)(1 + i), expdata[i]);
            }
            ret = FlashDrv_CommandSequence(obj);
        }
    }
    return ret;
}

void FlashDrv_IrqHandler(FlashDrvType *obj)
{
    FtfcReg_SetFstatCcifClr(obj->reg, 1);
    if (dflash_owner == DFLASH_READY && obj->callback != NULL)
    {
        obj->callback();
    }
}

void FlashDrv_SetCmdDoneIrqEn(FlashDrvType *obj, bool en)
{
    FtfcReg_SetFcnfgCcifIE(obj->reg, en ? 1 : 0);
}

FlashDrv_Status FlashDrv_SetFlexRam(FlashDrvType *obj, bool eeeramen)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;

    if(!FlashDrv_CommandReady(obj))
    {
        ret = FLASHDRV_STATUS_BUSY;
    }
    else
    {
        FlashDrv_ClearCommandState(obj);
        FtfcReg_SetFccob(obj->reg, 0, FLASHDRV_OPCMD_SETFRAM);
        FtfcReg_SetFccob(obj->reg, 1, eeeramen ? 1 : 0);
        ret = FlashDrv_CommandSequence(obj);

        if(eeeramen && !FtfcReg_GetFstatEeeRamRdy(obj->reg))
        {
            ret |= FLASHDRV_STATUS_ERROR;
        }

        if(!eeeramen && !FtfcReg_GetFstatRamRdy(obj->reg))
        {
            ret |= FLASHDRV_STATUS_ERROR;
        }
        ret |= ((FtfcReg_GetFstatFtfcSecF(obj->reg) | FtfcReg_GetFstatFtfcDedF(obj->reg)) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
        ret |= (FtfcReg_GetFstatEeeStpgErrF(obj->reg) == 1) ? FLASHDRV_STATUS_ERROR: FLASHDRV_STATUS_SUCCESS;
    }

    return ret;
}

FlashDrv_Status FlashDrv_UpdateEeeRam(FlashDrvType *obj, uint32_t offset, uint8_t *srcdata, uint32_t sz)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;

    uint8_t  *pdsteram8  = 0;
    uint16_t *pdsteram16 = 0;
    uint32_t *pdsteram32 = 0;
    uint8_t  *psrc8      = 0;
    uint16_t *psrc16     = 0;
    uint32_t *psrc32     = 0;
    uint32_t  i = 0, cnt = 0;

    if (dflash_owner != DFLASH_READY) {
        return FLASHDRV_STATUS_BUSY;
    }
    if(!(obj->eeevld) || FtfcReg_GetFstatRamRdy(obj->reg) == 1 || FtfcReg_GetFstatEeeFlov(obj->reg) == 1 || FtfcReg_GetEfProtection(obj->reg) != 0x0)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(offset + sz > FLASHDRV_FLEXRAM_SIZE || sz == 0)
    {
        ret = FLASHDRV_STATUS_ERROR;
    }

    if(ret != FLASHDRV_STATUS_SUCCESS)
    {
        return ret;
    }

    if(FtfcReg_GetFcnfgAutoGc(obj->reg) == 0)
    {
        FtfcReg_SetFcnfgAutoGc(obj->reg, 1);
    }
    pdsteram8 = (uint8_t *)(FLASHDRV_FLEXRAM_ADDR + offset);
    FlashDrv_ClearCommandState(obj);
    if(IS_ALIGNED(offset, (uint32_t)4) && IS_ALIGNED(sz, (uint32_t)4))
    {
        pdsteram32 = (uint32_t *)pdsteram8;
        psrc32      = (uint32_t *)srcdata;
        cnt          = sz / 4;
        for(i = 0; i < cnt; i++)
        {
            pdsteram32[i] = psrc32[i];
            while(0 == FtfcReg_GetFstatEeeRamRdy(obj->reg))
            {
            }
        }
    }
    else if(IS_ALIGNED(offset, (uint32_t)2) && IS_ALIGNED(sz, (uint32_t)2))
    {
        pdsteram16 = (uint16_t *)pdsteram8;
        psrc16      = (uint16_t *)srcdata;
        cnt          = sz / 2;
        for(i = 0; i < cnt; i++)
        {
            pdsteram16[i] = psrc16[i];
            while(0 == FtfcReg_GetFstatEeeRamRdy(obj->reg))
            {
            }
        }
    }
    else
    {
        psrc8 = (uint8_t *)srcdata;
        cnt    = sz;
        for(i = 0; i < cnt; i++)
        {
            pdsteram8[i] = psrc8[i];
            while(0 == FtfcReg_GetFstatEeeRamRdy(obj->reg))
            {
            }
        }
    }

    ret |= ((FtfcReg_GetFstatFtfcSecF(obj->reg) | FtfcReg_GetFstatFtfcDedF(obj->reg)) == 1) ? FLASHDRV_STATUS_WARNING : FLASHDRV_STATUS_SUCCESS;
    ret |= ((FtfcReg_GetFstatEeeFlov(obj->reg) | FtfcReg_GetFstatEeeStpgErrF(obj->reg)) == 1) ? FLASHDRV_STATUS_ERROR: FLASHDRV_STATUS_SUCCESS;
    return ret;
}

bool FlashDrv_GetEeeAutoGcEn(FlashDrvType *obj)
{
    bool eeegcen = false;

    eeegcen = (FtfcReg_GetFcnfgAutoGc(obj->reg) == 1);

    return eeegcen;
}

void FlashDrv_SetEeeAutoGcEn(FlashDrvType *obj, bool eeegcen)
{
    FtfcReg_SetFcnfgAutoGc(obj->reg, eeegcen ? 1 : 0);
}

bool FlashDrv_GetEeeEn(FlashDrvType *obj)
{
    bool eeeen = false;

    eeeen = (FtfcReg_GetFstatEeeVld(obj->reg) == 1);

    return eeeen;
}

bool FlashDrv_GetEeeRamRdy(FlashDrvType *obj)
{
    bool eeeramrdy = false;

    eeeramrdy = (FtfcReg_GetFstatEeeRamRdy(obj->reg) == 1);

    return eeeramrdy;
}

FlashDrv_Status FlashDrv_GetEeeRamProtection(FlashDrvType *obj, uint8_t *protectstatus)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;

    if(!(obj->eeevld))
    {
        ret = FLASHDRV_STATUS_UNSUPPORTED;
    }
    else
    {
        *protectstatus = FtfcReg_GetEfProtection(obj->reg);
    }

    return ret;
}

FlashDrv_Status FlashDrv_GetPFlashProtection(FlashDrvType *obj, uint32_t *protectstatus0, uint32_t *protectstatus1)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;

    *protectstatus0 = FtfcReg_GetPfProtection0(obj->reg);
    *protectstatus1 = FtfcReg_GetPfProtection1(obj->reg);

    return ret;
}

FlashDrv_Status FlashDrv_GetDFlashProtection(FlashDrvType *obj, uint16_t *protectstatus)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;

    *protectstatus = FtfcReg_GetDfProtection(obj->reg);

    return ret;
}

FlashDrv_Status FlashDrv_GetSecProtection(FlashDrvType *obj, uint8_t *protectstatus)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;

    *protectstatus = FtfcReg_GetSecProtection(obj->reg);

    return ret;
}

FlashDrv_Status FlashDrv_SetSecProtection(FlashDrvType *obj, uint8_t prctval)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    uint8_t prctvalrl =0;
    FtfcReg_SetSecProtection(obj->reg, prctval);
    prctvalrl = FtfcReg_GetSecProtection(obj->reg);
    ret = ((prctval ^ prctvalrl) == 0) ? FLASHDRV_STATUS_SUCCESS : FLASHDRV_STATUS_WARNING;

    return ret;
}

FlashDrv_Status FlashDrv_SetEeeRamProtection(FlashDrvType *obj, uint8_t prctval)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    uint8_t prctvalrl =0;
    if(!(obj->eeevld))
    {
        ret = FLASHDRV_STATUS_UNSUPPORTED;
    }
    else
    {
        FtfcReg_SetEfProtection(obj->reg, prctval);
        prctvalrl = FtfcReg_GetEfProtection(obj->reg);
        ret = ((prctval ^ prctvalrl) == 0) ? FLASHDRV_STATUS_SUCCESS : FLASHDRV_STATUS_WARNING;
    }

    return ret;
}

FlashDrv_Status FlashDrv_SetPFlashProtection(FlashDrvType *obj, uint32_t prctval0, uint32_t prctval1)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    uint32_t prctvalrl =0;
    FtfcReg_SetPfProtection0(obj->reg, prctval0);
    FtfcReg_SetPfProtection1(obj->reg, prctval1);

    prctvalrl = FtfcReg_GetPfProtection0(obj->reg);
    ret = ((prctval0 ^ prctvalrl) == 0) ? FLASHDRV_STATUS_SUCCESS : FLASHDRV_STATUS_WARNING;
    prctvalrl = FtfcReg_GetPfProtection1(obj->reg);
    ret |= ((prctval1 ^ prctvalrl) == 0) ? FLASHDRV_STATUS_SUCCESS : FLASHDRV_STATUS_WARNING;

    return ret;
}

FlashDrv_Status FlashDrv_SetDFlashProtection(FlashDrvType *obj, uint16_t prctval)
{
    FlashDrv_Status ret = FLASHDRV_STATUS_SUCCESS;
    uint32_t prctvalrl =0;

    FtfcReg_SetDfProtection(obj->reg, prctval);
    prctvalrl = FtfcReg_GetDfProtection(obj->reg);
    ret = ((prctval ^ prctvalrl) == 0) ? FLASHDRV_STATUS_SUCCESS : FLASHDRV_STATUS_WARNING;

    return ret;
}
