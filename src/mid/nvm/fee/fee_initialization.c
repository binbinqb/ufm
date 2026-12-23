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

/**
 * @file    fee_initialization.c
 * @brief   Mount the legacy FEE sectors without guessing which record is current.
 * @author  binbina <qingbinjia@qq.com> (UFM changes)
 */
/*
 * Fee_InitializationJob -> classify each entire sector, then each redundant header.
 *   erased + erased / exact first-format prefix -> create the first sector
 *   EN + erased -> index replay; END + erased -> strict, read-only replay
 *   EN + readable migration -> compare both index chains; never repair or erase
 *   other combinations / failed probes -> ERROR, jobs remain closed
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stddef.h>
#include "fee_initialization.h"
#include "fee_extra.h"
#include "fee_types.h"
#include "fee_trace.h"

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
 * the static
 ******************************************************************************/
static void Fee_InitializationCheckSector(const FeeType *obj);
static void Fee_InitializationSector(const FeeType *obj);
static void Fee_InitializationFindActiveSector(const FeeType *obj);
static void Fee_InitializationFirstSector(const FeeType *obj);
static void Fee_InitializationUnEraseSector(const FeeType *obj);
static void Fee_InitializationFinish(const FeeType *obj);

/*******************************************************************************
 * the functions
 ******************************************************************************/
void Fee_EntryInitialization(const FeeType *obj)
{
    obj->runtime->jobs->accept = false;
    obj->runtime->activeSector = NULL;
    obj->runtime->compareSector = NULL;
    obj->runtime->strictIndex = false;
    obj->runtime->initializationFsm = FEE_INITIALIZATION_SECTOR;
}

bool Fee_InitializationJob(const FeeType *obj)
{
    bool ret = false;
    switch(obj->runtime->initializationFsm)
    {
    case FEE_INITIALIZATION_SECTOR:
        {
            Fee_InitializationSector(obj);
            break;
        }
    case FEE_INITIALIZATION_CHECK_SECTOR:
        {
            Fee_InitializationCheckSector(obj);
            break;
        }
    case FEE_INITIALIZATION_FIND_ACTIVE_SECTOR:
        {
            Fee_InitializationFindActiveSector(obj);
            break;
        }
    case FEE_INITIALIZATION_UNINITIALIZATION_ERASE_SECTOR:
        {
            Fee_InitializationUnEraseSector(obj);
            break;
        }
    case FEE_INITIALIZATION_UNINITIALIZATION:
        {
            Fee_InitializationFirstSector(obj);
            break;
        }
    case FEE_INITIALIZATION_FINISH:
        {
            Fee_InitializationFinish(obj);
            ret = true;
            break;
        }
    default:
        {
            FEE_DBG_INITIALIZATION_FSM_ERROR_ENTRY();
            break;
        }
    }
    return ret;
}

/** @brief Test a bounded byte range against one erased or fill value. */
static bool Fee_AllBytesAre(const uint8_t *data, uint32_t count, uint8_t value)
{
    for (uint32_t i = 0; i < count; ++i) {
        if (data[i] != value) {
            return false;
        }
    }
    return true;
}

/** @brief Verify one four-byte marker for the expected position in the commit sequence. */
static bool Fee_MarkerMatches(const Fee_MethodType *method, const uint8_t *word, uint8_t flag)
{
    if (word[FEE_SECTOR_HEAD_MARK_IDX] != FEE_SECTOR_VALID_WORD ||
        word[FEE_SECTOR_HEAD_FLAG_IDX] != flag ||
        word[FEE_SECTOR_HEAD_FILL_IDX] != FEE_SECTOR_FILL_WORD) {
        return false;
    }
    return method->crc8((void *)word, FEE_SECTOR_HEAD_CRC_LEN) == word[FEE_SECTOR_HEAD_CRC_IDX];
}

/** @brief Read one independent header: -1 unknown, 0 erased, 1..4 committed prefix.
 * @param[out] pristine Exact marker prefix followed by erased bytes.
 * @param[out] sealed All four marker pairs and the completed fill match the writer.
 */
static int Fee_ReadPrefix(const FeeType *obj, Fee_AddressType address, bool *pristine, bool *sealed)
{
    uint8_t *header = obj->buff;
    const Fls_StateType state = obj->flsMethod->read(address, header, FEE_SECTOR_HEAD_SIZE);
    *pristine = false;
    *sealed = false;
    if (state == FLS_STATE_NOT_WRITTEN) {
        *pristine = true;
        return 0;
    }
    if (state != FLS_STATE_OK) {
        return -1;
    }

    int depth = 0;
    bool complete = true;
    for (unsigned slot = 0; slot < FEE_SECTOR_HEAD_MARK_NUM; ++slot) {
        uint8_t *word = header + slot * FEE_SECTOR_HEAD_INFO_LEN;
        if (Fee_AllBytesAre(word, FEE_SECTOR_HEAD_INFO_LEN, 0xffU)) {
            continue;
        }
        if (slot != (unsigned)depth) {
            return -1; /* A programmed marker beyond a hole is not a prefix. */
        }
        const uint8_t flag = (uint8_t)(slot + FEE_SECTOR_INIT_FLAG_WORD);
        bool primary = Fee_MarkerMatches(obj->flsMethod, word, flag);
        bool mirror = Fee_MarkerMatches(obj->flsMethod, word + FEE_SECTOR_HEAD_INFO_BACKUP_AREA_LEN, flag);
        if (!primary && !mirror) {
            return -1;
        }
        if (!primary || !mirror) {
            complete = false;
        }
        ++depth;
    }

    const unsigned used = FEE_SECTOR_HEAD_MARK_NUM * FEE_SECTOR_HEAD_INFO_LEN;
    const bool unfilled = Fee_AllBytesAre(header + used, FEE_SECTOR_HEAD_SIZE - used, 0xffU);
    if (depth < FEE_SECTOR_HEAD_MARK_NUM && !unfilled) {
        return -1; /* Padding is written only after the final enable marker. */
    }
    if (!unfilled && depth == FEE_SECTOR_HEAD_MARK_NUM) {
        bool found_blank = false;
        for (unsigned i = used; i < FEE_SECTOR_HEAD_SIZE; i += Fee_BLOCK_WRITE_ALIGNED_SIZE) {
            const uint8_t *phrase = header + i;
            if (Fee_AllBytesAre(phrase, Fee_BLOCK_WRITE_ALIGNED_SIZE, 0xffU)) {
                found_blank = true;
            } else if (found_blank || !Fee_AllBytesAre(phrase, Fee_BLOCK_WRITE_ALIGNED_SIZE, FEE_SECTOR_FILL_WORD)) {
                return -1; /* Only a prefix of full zero-fill phrases is a known EN encoding. */
            }
        }
    }
    *pristine = complete && unfilled;
    if (depth == FEE_SECTOR_HEAD_MARK_NUM && complete) {
        *sealed = Fee_AllBytesAre(header + used, FEE_SECTOR_HEAD_SIZE - used, FEE_SECTOR_FILL_WORD);
    }
    return depth;
}

/** @brief Check both complete, pristine INIT/START/END headers with the cold-mount decoder. */
bool Fee_ConfirmGcEnd(const FeeType *obj, const Fee_SectorConfigType *sector)
{
    bool pristine;
    bool sealed;
    int depth = Fee_ReadPrefix(obj, sector->startAddr, &pristine, &sealed);
    if (depth != 3 || !pristine) {
        return false;
    }
    depth = Fee_ReadPrefix(obj, FEE_SECTOR_BACKUP_HEAD_ADDR(sector), &pristine, &sealed);
    return depth == 3 && pristine;
}

/** @brief Only first-format writes the tail marker first, before any user data exists. */
static bool Fee_IsFirstFormatPrefix(const FeeType *obj, const Fee_SectorConfigType *sector,
                                    int head, int tail)
{
    if (sector != obj->sector->sectors || tail <= 0 || head >= FEE_SECTOR_HEAD_MARK_NUM) {
        return false;
    }
    if (tail != head && tail != head + 1) {
        return false;
    }
    Fee_AddressType first = sector->startAddr + FEE_SECTOR_HEAD_SIZE;
    const uint32_t bytes = (uint32_t)(FEE_SECTOR_BACKUP_HEAD_ADDR(sector) - first);
    return obj->flsMethod->isWriteable(first, bytes) == FLS_STATE_OK;
}

/** @brief Classify one sector without changing media; uncertainty closes its append frontier. */
static void Fee_ClassifySector(const FeeType *obj, const Fee_SectorConfigType *sector)
{
    const Fls_StateType blank = Fee_ProbeSectorBlank(sector, obj->flsMethod);
    if (blank == FLS_STATE_OK) {
        sector->info->status = FEE_SECTOR_ERASE;
        return;
    }
    if (blank != FLS_STATE_NOT_WRITABLE) {
        sector->info->errors = FEE_SECTOR_READ_ERROR;
        return; /* An unreadable sector may conceal another active generation. */
    }
    bool head_pristine;
    bool tail_pristine;
    bool head_sealed;
    bool tail_sealed;
    const int head = Fee_ReadPrefix(obj, sector->startAddr, &head_pristine, &head_sealed);
    const int tail = Fee_ReadPrefix(obj, FEE_SECTOR_BACKUP_HEAD_ADDR(sector), &tail_pristine, &tail_sealed);

    /* First format writes tail before head. Retry only when every byte outside that exact
     * prefix (including all data and indices) is proved erased; never erase a record. */
    if (head_pristine && tail_pristine && Fee_IsFirstFormatPrefix(obj, sector, head, tail)) {
        sector->info->status = FEE_SECTOR_UNUSED;
        return;
    }
    if (head == FEE_SECTOR_HEAD_MARK_NUM || tail == FEE_SECTOR_HEAD_MARK_NUM) {
        sector->info->status = FEE_SECTOR_EN_FINISH;
        if (!head_sealed || !tail_sealed) {
            sector->info->headInfoAddr = NULL; /* Read the complete copy; never repair the other. */
        }
        return;
    }
    if (head == 2 && tail == 2 && head_pristine && tail_pristine) {
        sector->info->status = FEE_SECTOR_START_HAND_FINISH;
        return;
    }
    if (head == 3 && tail == 3 && head_pristine && tail_pristine) {
        sector->info->status = FEE_SECTOR_END_HAND_FINISH;
        return;
    }
    sector->info->status = FEE_SECTOR_UNDEFINE;
    sector->info->errors = FEE_SECTOR_UNDEFINE_ERROR;
}

static void Fee_InitializationCheckSector(const FeeType *obj)
{
    for (int i = 0; i < obj->sector->sectorSize; ++i) {
        Fee_ClassifySector(obj, &obj->sector->sectors[i]);
    }
    obj->runtime->initializationFsm = FEE_INITIALIZATION_FIND_ACTIVE_SECTOR;
}

static void Fee_InitializationSector(const FeeType *obj)
{
    /* V1 has exactly two nonoverlapping regions. Never probe an unbounded layout. */
    const Fee_SectorType *layout = obj->sector;
    if (layout == NULL || layout->sectorSize != 2U || layout->sectors == NULL) {
        obj->runtime->initializationFsm = FEE_INITIALIZATION_ERROR;
        return;
    }
    for (unsigned index = 0U; index < layout->sectorSize; ++index) {
        const Fee_SectorConfigType *sector = &layout->sectors[index];
        uintptr_t start = (uintptr_t)sector->startAddr;
        uintptr_t end = (uintptr_t)sector->endAddr;
        if (sector->info == NULL || start >= end || start % FEE_SECTION_LENGTH != 0U ||
            (end - start) % FEE_SECTION_LENGTH != 0U ||
            sector->eraseSectionNum != (end - start) / FEE_SECTION_LENGTH) {
            obj->runtime->initializationFsm = FEE_INITIALIZATION_ERROR;
            return;
        }
    }
    if ((uintptr_t)layout->sectors[0].startAddr < (uintptr_t)layout->sectors[1].endAddr &&
        (uintptr_t)layout->sectors[1].startAddr < (uintptr_t)layout->sectors[0].endAddr) {
        obj->runtime->initializationFsm = FEE_INITIALIZATION_ERROR;
        return;
    }
    /* Initialize sector runtime data. */
    Fee_SectorsInit(obj->sector);

    /* Initialize the state machine to the default state. */
    obj->runtime->initializationFsm = FEE_INITIALIZATION_CHECK_SECTOR;
}

/** @brief Decide which evidence can be used before opening FEE to any caller. */
static void Fee_InitializationFindActiveSector(const FeeType *obj)
{
    Fee_RunTimeType *run = obj->runtime;
    const Fee_SectorConfigType *first = &obj->sector->sectors[0];
    const Fee_SectorConfigType *second = &obj->sector->sectors[1];
    const Fee_SectorConfigType *source = first;
    const Fee_SectorConfigType *peer = second;

    run->initializationFsm = FEE_INITIALIZATION_ERROR;
    run->compareSector = NULL;
    run->strictIndex = false;
    run->activeSector = NULL;
    run->gcRuntime->backupSector = NULL;
    if (second->info->status == FEE_SECTOR_EN_FINISH ||
        first->info->status == FEE_SECTOR_ERASE) {
        source = second;
        peer = first;
    }

    switch (source->info->status) {
    case FEE_SECTOR_EN_FINISH:
        switch (peer->info->status) {
        case FEE_SECTOR_ERASE:
            break;
        case FEE_SECTOR_START_HAND_FINISH:
        case FEE_SECTOR_END_HAND_FINISH:
            run->compareSector = peer;
            run->strictIndex = true;
            break;
        default:
            return; /* Includes two EN: V1 has no generation, even if payloads match. */
        }
        break;
    case FEE_SECTOR_END_HAND_FINISH:
        if (peer->info->status != FEE_SECTOR_ERASE) {
            return;
        }
        run->strictIndex = true;
        break;
    case FEE_SECTOR_ERASE:
    case FEE_SECTOR_UNUSED:
        if (peer->info->status == FEE_SECTOR_ERASE) {
            run->initializationFsm = FEE_INITIALIZATION_UNINITIALIZATION;
        }
        return;
    default:
        return;
    }
    if (run->strictIndex) {
        source->info->headInfoAddr = NULL;
    }
    run->activeSector = source;
    run->initializationFsm = FEE_INITIALIZATION_FINISH;
}

static void Fee_InitializationFirstSector(const FeeType *obj)
{
    const Fee_SectorConfigType *activeSector;

    /* Get the first sector. */
    activeSector = Fee_GetFirstSector(obj->sector);

    /* Check whether the active sector is found. */
    if(activeSector != NULL)
    {
        /* Initialize the active sector. */
        obj->runtime->activeSector = activeSector;
        Fee_InitEraseSector(obj->runtime->activeSector);
        obj->runtime->initializationFsm = FEE_INITIALIZATION_UNINITIALIZATION_ERASE_SECTOR;
    }
    else
    {
        obj->runtime->initializationFsm = FEE_INITIALIZATION_ERROR;
    }
}

static void Fee_InitializationUnEraseSector(const FeeType *obj)
{
    /* Erase active sector. */
    Fee_EraseSector(obj->runtime->activeSector, obj->flsMethod);

    /* Check whether the active sector is in the error state. */
    /* If not, check whether it is in the erase state. */
    if(FEE_SECTOR_NOT_ERROR != obj->runtime->activeSector->info->errors)
    {
        obj->runtime->initializationFsm = FEE_INITIALIZATION_ERROR;
    }
    else if(FEE_SECTOR_ERASE == obj->runtime->activeSector->info->status)
    {
        /* Initialize the active sector. */
        obj->runtime->activeSector->info->status = FEE_SECTOR_UNUSED;
        Fee_SectorWriteHeadInfo(obj->runtime->activeSector, obj->flsMethod, obj->buff);
        if(FEE_SECTOR_NOT_ERROR != obj->runtime->activeSector->info->errors)
        {
            obj->runtime->initializationFsm = FEE_INITIALIZATION_ERROR;
            return;
        }
        obj->runtime->initializationFsm = FEE_INITIALIZATION_FINISH;
    }
}

static void Fee_InitializationFinish(const FeeType *obj)
{
    /* Check whether the active sector is NULL. */
    if(obj->runtime->activeSector != NULL)
    {
        /* Set the state of the active sector to the actvie state. */
        obj->runtime->activeSector->info->status = FEE_SECTOR_ACTIVE;
    }
    else
    {
        /* An irretrievable mistake. */
        FEE_DBG_STORAGE_ERROR_ENTRY();
    }
}
