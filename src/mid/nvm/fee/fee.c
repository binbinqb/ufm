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

/**
 * @file    fee.c
 * @brief   Dispatch foreground FEE jobs and rebuild record addresses from fixed index slots.
 * @author  binbina <qingbinjia@qq.com> (UFM changes)
 */
/*
 * [foreground, INIT] Fee_MainFunction -> Fee_InitializationJob classifies both sectors.
 * [later, RETRIEVAL] Fee_MainFunction -> Fee_RetrievalActiveSector rebuilds the map.
 *   Publish jobs only after replay; an unobservable or impossible index closes the mount.
 * Fee_Read / Fee_Write enqueue a caller-owned buffer. Fee_ReadJob checks both sources
 *   on a contested mount; Fee_WriteJob commits data before the fixed index, then notifies.
 * GC across foreground calls: capacity -> copy using source map -> both END headers ->
 *   strict target replay + compare each payload -> erase/probe source -> enable -> cold mount.
 * Before source erase, failure retains source reads. Afterwards, only mount evidence decides.
 */
#include <stddef.h>
#include "fee.h"
#include "fee_initialization.h"
#include "fee_trace.h"

/*******************************************************************************
 * the defines
 ******************************************************************************/

/*! \brief Macro for the start address of the block data
 */
#define FEE_BLOCK_DATA_START_ADDR (((Fee_AddressType)obj->runtime->activeSector->startAddr) + FEE_SECTOR_HEAD_SIZE)

/*! \brief Macro for the end address of the block data
 */
#define FEE_BLOCK_DATA_ADDR       (obj->runtime->activeSector->endAddr)

/*! \brief Macro for the start address of the block info
 */
#define FEE_BLOCK_INFO_START_ADDR (((Fee_AddressType)obj->runtime->activeSector->endAddr) - FEE_SECTOR_HEAD_SIZE - FEE_BLOCK_HEAD_INFO_SIZE)

/*! \brief Macro for the end address of the block info
 */
#define FEE_BLOCK_INFO_END_ADDR   (obj->runtime->activeSector->startAddr + FEE_SECTOR_HEAD_SIZE)

/*! \brief Get a macro for a block object
 */
#define Fee_GetBlock(obj, idx)    (&obj->blocks[idx])

/*******************************************************************************
 * the typedefs
 ******************************************************************************/

/*******************************************************************************
 * the globals
 ******************************************************************************/

/*******************************************************************************
 * the static
 ******************************************************************************/
static bool                        Fee_OnEntryRetrievalJob(const FeeType *obj);
static void                        Fee_ConfirmAppendSpace(const FeeType *obj);
static bool                        Fee_RetrievalActiveSector(const FeeType *obj);
static bool                        Fee_ReadJob(const FeeType *obj);
static bool                        Fee_WriteJob(const FeeType *obj);
static bool Fee_GcJob(const FeeType *obj);
static bool Fee_GcCanFit(const FeeType *obj, const Fee_BlockType *pending);
static uint16_t                    Fee_SearchBlock(const Fee_SectorType *obj, uint16_t blockNumber);

/*******************************************************************************
 * the functions
 ******************************************************************************/

void Fee_Configure(const FeeType *obj)
{
    obj->runtime->gcRuntime->gcFsm = FEE_GC_INIT;
    /* Initialize system job request. */
    Fee_InitJob(obj->runtime->jobs->sysJob);

    /* Initialize user job request. */
    Fee_InitJob(obj->runtime->jobs->userJob);

    /* Initialize to reject request status. */
    obj->runtime->jobs->accept = false;

    /* Initialize the status of the main function. */
    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_INITIALIZATION;

    Fee_EntryInitialization(obj);
}

void Fee_MainFunction(const FeeType *obj)
{
    switch(obj->runtime->mainFunFsm)
    {
    case FEE_MAIN_FUN_FSM_INITIALIZATION:
        {
            if(Fee_InitializationJob(obj))
            {
                if(Fee_OnEntryRetrievalJob(obj))
                {
                    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_RETRIEVAL;
                }
                else
                {
                    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_ERROR;
                }
            }
            else if(FEE_INITIALIZATION_ERROR == obj->runtime->initializationFsm)
            {
                obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_ERROR;
            }
            break;
        }
    case FEE_MAIN_FUN_FSM_RETRIEVAL:
        {
            if(Fee_RetrievalActiveSector(obj))
            {
                Fee_ConfirmAppendSpace(obj);
                Fee_EnableJobs(obj->runtime->jobs);
                obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_IDLE;
            }
            break;
        }
    case FEE_MAIN_FUN_FSM_IDLE:
        {
            if(Fee_GetSysJob(obj->runtime->jobs, obj->runtime->job))
            {
                if(obj->runtime->job->op == FEE_JOB_OP_GC)
                {
                    obj->runtime->gcRuntime->state = FEE_GC_STATE_NO_ERROR;
                    obj->runtime->gcRuntime->gcFsm = FEE_GC_INIT;
                    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_GC;
                }
            }
            else if(Fee_GetUserJob(obj->runtime->jobs, obj->runtime->job))
            {
                if(obj->runtime->job->op == FEE_JOB_OP_READ)
                {
                    const Fee_SectorConfigType *peer = obj->runtime->compareSector;
                    if (peer != NULL) {
                        peer->info->remAddr = peer->startAddr + FEE_SECTOR_HEAD_SIZE;
                        peer->info->searchAddr = FEE_SECTOR_BACKUP_HEAD_ADDR(peer) - FEE_BLOCK_HEAD_INFO_SIZE;
                        obj->runtime->compareRecord = NULL;
                    }
                    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_READ;
                }
                else if(obj->runtime->job->op == FEE_JOB_OP_WRITE)
                {
                    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_WRITE;
                }
                else
                {
                    /* Do nothing. */
                }
            }
            break;
        }
    case FEE_MAIN_FUN_FSM_READ:
        {
            /* polyspace-begin DEFECT:USELESS_IF [ Not a defect: Medium ] "Ensure consistent code style between top and bottom." */
            if(Fee_ReadJob(obj))
            {
                /* Clear current request job. */
                Fee_InitJob(obj->runtime->jobs->userJob);
                obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_IDLE;
            }
            /* polyspace-end DEFECT:USELESS_IF [ Not a defect: Medium ] "Ensure consistent code style between top and bottom." */
            break;
        }
    case FEE_MAIN_FUN_FSM_WRITE:
        {
            /* polyspace-begin DEFECT:USELESS_IF [ Not a defect: Medium ] "Ensure consistent code style between top and bottom." */
            if(Fee_WriteJob(obj))
            {
                /* Clear current request job. */
                Fee_InitJob(obj->runtime->jobs->userJob);
                obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_IDLE;
            }
            /* polyspace-end DEFECT:USELESS_IF [ Not a defect: Medium ] "Ensure consistent code style between top and bottom." */
            break;
        }
    case FEE_MAIN_FUN_FSM_GC:
        {
            if(Fee_GcJob(obj))
            {
                /* Clear current request job. */
                Fee_InitJob(obj->runtime->jobs->sysJob);

                if (obj->runtime->gcRuntime->gcFsm == FEE_GC_ERROR) {
                    obj->runtime->jobResult = FEE_JOB_RESULT_NOT_OK;
                }
                if (obj->runtime->gcRuntime->gcFsm == FEE_GC_ERROR &&
                    obj->runtime->activeSector->info->status == FEE_SECTOR_ACTIVE) {
                    /* This process still knows the untouched source; no writes or automatic GC retries. */
                    obj->runtime->activeSector->info->headInfoAddr = NULL;
                    Fee_EnableJobs(obj->runtime->jobs);
                    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_IDLE;
                } else {
                    /* Source erase may have started. Never publish the old RAM map as authoritative. */
                    obj->runtime->gcRuntime->gcFsm = FEE_GC_REMOUNT;
                    Fee_EntryInitialization(obj);
                    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_INITIALIZATION;
                }
            }
            break;
        }
    default:
        {
            FEE_DBG_MAIN_FSM_ERROR_ENTRY();
            break;
        }
    }
}

Fee_ReturnType Fee_Read(const FeeType *obj, uint16_t blockNumber, uint16_t blockOffset, uint8_t *dataBuffer, NotificationPtrType notificationPtr)
{
    Fee_ReturnType          ret = FEE_RETURN_NOT_OK;
    Fee_JobControlBlockType config;
    uint16_t                blockIdx;

    if (dataBuffer == NULL || blockOffset != 0U) {
        return FEE_RETURN_NOT_OK; /* The ABI supplies a full-record buffer, not a slice. */
    }

    /* Find the index of the block. */
    blockIdx = Fee_SearchBlock(obj->sector, blockNumber);

    /* Check whether the index is invalid. */
    if(FEE_INVALID_BLOCK_INDEX != blockIdx)
    {
        /* Initialize read request configuration. */
        config.blockIdx        = blockIdx;
        config.blockOffset     = blockOffset;
        config.dataBuffPtr     = dataBuffer;
        config.notificationPtr = notificationPtr;
        config.op              = FEE_JOB_OP_READ;
        config.lock            = FEE_JOB_LOCK;

        /* Check if there is already a request. */
        if(false == Fee_QueryUserJobIsLock(obj->runtime->jobs))
        {
            /* Configuration Request. */
            if(Fee_SetUserJob(obj->runtime->jobs, &config))
            {
                /* Configure job Status. */
                obj->runtime->jobResult = FEE_JOB_RESULT_PENDING;
                ret                     = FEE_RETURN_OK;
            }
        }
    }
    else
    {
        /* Configure job Status. */
        obj->runtime->jobResult = FEE_JOB_RESULT_BL_INVALID;
    }
    return ret;
}

Fee_ReturnType Fee_Write(const FeeType *obj, uint16_t blockNumber, uint8_t *dataBuffer, NotificationPtrType notificationPtr)
{
    Fee_ReturnType          ret = FEE_RETURN_NOT_OK;
    Fee_JobControlBlockType config;
    uint16_t                blockIdx;

    /* Find the index of the block. */
    blockIdx = Fee_SearchBlock(obj->sector, blockNumber);

    /* Check whether the index is invalid. */
    if(0xFFFF != blockIdx)
    {
        const Fee_SectorConfigType *active = obj->runtime->activeSector;
        if (!obj->runtime->jobs->accept || active == NULL || active->info->headInfoAddr == NULL)
        {
            /* A busy rebuild or unproven frontier cannot accept a write or queue GC. */
            return FEE_RETURN_NOT_OK;
        }
        if (Fee_QueryUserJobIsLock(obj->runtime->jobs))
        {
            /* Do not queue a GC behind an unfinished header commit. */
            return FEE_RETURN_NOT_OK;
        }

        /* Check whether the remaining space is sufficient for storage. */
        if(Fee_CheckRemSpace(obj->runtime->activeSector, Fee_GetBlock(obj->sector, blockIdx)))
        {
            /* Initialize write request configuration. */
            config.blockIdx        = blockIdx;
            config.dataBuffPtr     = dataBuffer;
            config.notificationPtr = notificationPtr;
            config.op              = FEE_JOB_OP_WRITE;
            config.lock            = FEE_JOB_LOCK;

            if (Fee_SetUserJob(obj->runtime->jobs, &config))
            {
                obj->runtime->jobResult = FEE_JOB_RESULT_PENDING;
                ret = FEE_RETURN_OK;
            }
        }
        else
        {
            if (!Fee_GcCanFit(obj, Fee_GetBlock(obj->sector, blockIdx))) {
                obj->runtime->jobResult = FEE_JOB_RESULT_FULL;
                return FEE_RETURN_NOT_OK;
            }
            Fee_InitJob(&config);
            config.op = FEE_JOB_OP_GC;
            if (Fee_SetSysJob(obj->runtime->jobs, &config)) {
                /* From queueing to remount, GC exclusively owns the single RAM index. */
                Fee_DisableJobs(obj->runtime->jobs);
            }
        }
    }
    else
    {
        obj->runtime->jobResult = FEE_JOB_RESULT_BL_INVALID;
    }

    return ret;
}

Fee_JobResultType Fee_GetJobResult(const FeeType *obj)
{
    return obj->runtime->jobResult;
}

Fee_StatusType Fee_GetStatus(const FeeType *obj)
{
    Fee_StatusType ret = FEE_STATUS_UNKNOW;

    if(FEE_MAIN_FUN_FSM_GC == obj->runtime->mainFunFsm)
    {
        ret = FEE_STATUS_GC;
    }
    else if(FEE_MAIN_FUN_FSM_READ == obj->runtime->mainFunFsm)
    {
        ret = FEE_STATUS_READ;
    }
    else if(FEE_MAIN_FUN_FSM_WRITE == obj->runtime->mainFunFsm)
    {
        ret = FEE_STATUS_WRITE;
    }
    else if(FEE_MAIN_FUN_FSM_IDLE == obj->runtime->mainFunFsm)
    {
        ret = FEE_STATUS_IDLE;
        const Fee_JobControlBlockType *queued = obj->runtime->jobs->sysJob;
        if (queued->lock == FEE_JOB_LOCK && queued->op == FEE_JOB_OP_GC) {
            ret = FEE_STATUS_GC; /* GC owns the gate before its first foreground tick. */
        }
    }
    else if(FEE_MAIN_FUN_FSM_ERROR == obj->runtime->mainFunFsm)
    {
        ret = FEE_STATUS_ERROR;
    }
    else if (FEE_MAIN_FUN_FSM_INITIALIZATION == obj->runtime->mainFunFsm ||
             FEE_MAIN_FUN_FSM_RETRIEVAL == obj->runtime->mainFunFsm) {
        ret = FEE_STATUS_UNINIT;
        if (obj->runtime->gcRuntime->gcFsm == FEE_GC_REMOUNT) {
            ret = FEE_STATUS_GC; /* A waiting NVM write may retry only after index replay. */
        }
    }
    else
    {
        ret = FEE_STATUS_UNKNOW;
    }

    return ret;
}

void Fee_GetVersionInfo(Fee_VersionInfoType *versionInfoPtr)
{
    if(NULL != versionInfoPtr)
    {
        versionInfoPtr->sw_major_version = FEE_SW_MAJOR_VERSION;
        versionInfoPtr->sw_minor_version = FEE_SW_MINOR_VERSION;
        versionInfoPtr->sw_patch_version = FEE_SW_PATCH_VERSION;
    }
}

static bool Fee_OnEntryRetrievalJob(const FeeType *obj)
{
    bool ret = false;
    int  blockIdx;

    if(NULL != obj)
    {
        if(NULL != obj->runtime->activeSector)
        {
            /* Initialize the block index table. */
            for(blockIdx = 0; blockIdx < obj->sector->blockSize; blockIdx++)
            {
                Fee_BlockSetPhyAddr(obj->sector->blocks[blockIdx].info, NULL);
            }
            
            /* Sector initialization supplies the tentative frontier or NULL for read-only. */
            /* The variable search points to the bottom of the sector. */
            obj->runtime->activeSector->info->searchAddr = FEE_BLOCK_INFO_START_ADDR;
            /* Prepare to find the starting address of the remaining space. */
            obj->runtime->activeSector->info->remAddr = FEE_BLOCK_DATA_START_ADDR;
            /* Return true. */
            ret = true;
        }
    }
    return ret;
}

/** @brief Allow appends only if the complete free interval is proven erased. */
static void Fee_ConfirmAppendSpace(const FeeType *obj)
{
    Fee_SectorInfoType *info = obj->runtime->activeSector->info;
    const uintptr_t first = (uintptr_t)info->remAddr;
    const uintptr_t head = (uintptr_t)info->headInfoAddr;

    /* data grows -> [first, head + header size) <- indexes grow
     * Never decode the gap: it may contain orphan data or a hidden legacy index. */
    if (head == 0U) {
        return;
    }
    if (first < (uintptr_t)FEE_BLOCK_DATA_START_ADDR || first > head ||
        head > (uintptr_t)FEE_BLOCK_INFO_START_ADDR) {
        info->headInfoAddr = NULL;
        return;
    }
    const uint32_t bytes = (uint32_t)(head - first) + FEE_BLOCK_HEAD_INFO_SIZE;
    if (obj->flsMethod->isWriteable(info->remAddr, bytes) != FLS_STATE_OK) {
        info->headInfoAddr = NULL;
    }
}

/** @brief Return true only when the sampled index slot contains a programmed byte. */
static bool Fee_HasIndexBytes(const uint8_t *slot)
{
    for (uint32_t i = 0U; i < FEE_BLOCK_HEAD_INFO_SIZE; ++i) {
        if (slot[i] != 0xffU) {
            return true;
        }
    }
    return false;
}

typedef enum {
    FEE_SCAN_MORE, FEE_SCAN_COMPLETE, FEE_SCAN_INVALID
} Fee_ScanStep;

/** @brief Verify one V1 index or the entire remaining gap; RAM and I/O are bounded per call.
 * @param[in] filter NULL builds the source map; otherwise retain only that key's latest peer address.
 * @note The normal D02 path may recover legacy torn chains. This stricter path never guesses
 *       when the other sector is a second possible source or when only END survives.
 */
static Fee_ScanStep Fee_ScanRecoverySlot(const FeeType *obj, const Fee_SectorConfigType *sector,
                                         const Fee_BlockType *filter)
{
    Fee_SectorInfoType *info = sector->info;
    const uintptr_t slot = (uintptr_t)info->searchAddr;
    const uintptr_t data = (uintptr_t)info->remAddr;
    const uintptr_t limit = slot + FEE_BLOCK_HEAD_INFO_SIZE;
    if (data > limit) {
        return FEE_SCAN_INVALID;
    }
    if (data == limit) {
        return FEE_SCAN_COMPLETE;
    }
    Fls_StateType blank = FLS_STATE_OK;
    if (data <= slot) {
        blank = obj->flsMethod->isWriteable(info->searchAddr, FEE_BLOCK_HEAD_INFO_SIZE);
    }
    if (blank == FLS_STATE_OK) {
        const uint32_t gap = (uint32_t)(limit - data);
        if (obj->flsMethod->isWriteable(info->remAddr, gap) == FLS_STATE_OK) {
            return FEE_SCAN_COMPLETE;
        }
        return FEE_SCAN_INVALID; /* A later index or orphan payload may be hidden here. */
    }
    if (blank != FLS_STATE_NOT_WRITABLE) {
        return FEE_SCAN_INVALID;
    }
    if (obj->flsMethod->read(info->searchAddr, obj->buff, FEE_BLOCK_HEAD_INFO_SIZE) != FLS_STATE_OK) {
        return FEE_SCAN_INVALID;
    }
    const Fee_BlockType *block = Fee_MatchBlock(obj->sector, obj->flsMethod, obj->buff);
    if (block == NULL || Fee_GetBlockHeadPhyAddr(obj->buff) != info->remAddr) {
        return FEE_SCAN_INVALID;
    }
    const uint32_t bytes = FEE_BLOCKSIZE(block->cfg);
    if (bytes == 0U || bytes > slot - data) {
        return FEE_SCAN_INVALID;
    }
    if (filter == NULL) {
        Fee_BlockSetPhyAddr(block->info, info->remAddr);
    } else if (block == filter) {
        obj->runtime->compareRecord = info->remAddr;
    }
    info->remAddr += bytes;
    info->searchAddr -= FEE_BLOCK_HEAD_INFO_SIZE;
    return FEE_SCAN_MORE;
}

/** @brief Quarantine an incomplete replay; false prevents the caller from publishing old keys. */
static bool Fee_RejectReplay(const FeeType *obj, Fee_SectorErrorType reason)
{
    Fee_SectorInfoType *info = obj->runtime->activeSector->info;
    info->errors = reason;
    info->headInfoAddr = NULL;
    obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_ERROR;
    return false;
}

/** @brief Read one fixed index slot per call, never search beyond a blank slot. */
static bool Fee_RetrievalActiveSector(const FeeType *obj)
{
    if (obj->runtime->strictIndex) {
        Fee_ScanStep step = Fee_ScanRecoverySlot(obj, obj->runtime->activeSector, NULL);
        if (step == FEE_SCAN_INVALID) {
            obj->runtime->mainFunFsm = FEE_MAIN_FUN_FSM_ERROR;
        }
        return step == FEE_SCAN_COMPLETE;
    }
    Fee_SectorInfoType *info = obj->runtime->activeSector->info;
    const uintptr_t head = (uintptr_t)info->searchAddr;
    if (head < (uintptr_t)info->remAddr || head <= (uintptr_t)FEE_BLOCK_INFO_END_ADDR) {
        info->headInfoAddr = NULL;
        return true; /* No proven free slot. Retain reads, not writes or GC. */
    }

    const Fls_StateType blank = obj->flsMethod->isWriteable(info->searchAddr, FEE_BLOCK_HEAD_INFO_SIZE);
    if (blank == FLS_STATE_OK) {
        if (info->headInfoAddr != NULL) {
            info->headInfoAddr = info->searchAddr;
        }
        return true; /* Fee_ConfirmAppendSpace still has to prove the full gap. */
    }
    /* The slot itself is not a proven gap. An unseen index may supersede every
     * address already collected. Do not publish a previous block, even read-only. */
    Fls_StateType read_state = blank;
    if (blank == FLS_STATE_NOT_WRITABLE) {
        read_state = obj->flsMethod->read(info->searchAddr, obj->buff, FEE_BLOCK_HEAD_INFO_SIZE);
    }
    if (read_state != FLS_STATE_OK) {
        return Fee_RejectReplay(obj, FEE_SECTOR_READ_ERROR);
    }

    const Fee_BlockType *block = Fee_MatchBlock(obj->sector, obj->flsMethod, obj->buff);
    if (block == NULL) {
        info->headInfoAddr = NULL;
        if (!Fee_HasIndexBytes(obj->buff)) {
            return Fee_RejectReplay(obj, FEE_SECTOR_READ_ERROR); /* NONBLANK and raw FF conflict. */
        }
        /* Legacy media can contain a confirmed C immediately below a torn B header.
         * Read the next fixed slot for compatibility, but never append to this chain. */
        info->searchAddr -= FEE_BLOCK_HEAD_INFO_SIZE;
        return false;
    }
    const uintptr_t data = (uintptr_t)Fee_GetBlockHeadPhyAddr(obj->buff);
    const uint32_t size = FEE_BLOCKSIZE(block->cfg);
    /* A recognizable index with impossible geometry is not an erased terminator.
     * Later entries can supersede the current RAM map (e.g. A -> replayed A -> C). */
    if (data < (uintptr_t)info->remAddr || data > head) {
        return Fee_RejectReplay(obj, FEE_SECTOR_UNDEFINE_ERROR);
    }
    if (data % Fee_BLOCK_WRITE_ALIGNED_SIZE != 0U || size > head - data) {
        return Fee_RejectReplay(obj, FEE_SECTOR_UNDEFINE_ERROR);
    }
    Fee_BlockSetPhyAddr(block->info, (Fee_AddressType)data);
    info->remAddr = block->info->phyAddr + size;
    info->searchAddr -= FEE_BLOCK_HEAD_INFO_SIZE;
    return false;
}

/** @brief Compare logical bytes, excluding alignment padding. Scratch is one phrase. */
static bool Fee_PeerRecordMatches(const FeeType *obj, const Fee_BlockType *block, const uint8_t *source)
{
    uint8_t chunk[Fee_BLOCK_WRITE_ALIGNED_SIZE];
    const uint32_t bytes = block->cfg->dataSize;
    for (uint32_t offset = 0U; offset < bytes; offset += sizeof(chunk)) {
        uint32_t count = bytes - offset;
        if (count > sizeof(chunk)) {
            count = sizeof(chunk);
        }
        if (obj->flsMethod->read(obj->runtime->compareRecord + offset, chunk, count) != FLS_STATE_OK) {
            return false;
        }
        if (memcmp(source + offset, chunk, count) != 0) {
            return false;
        }
    }
    return true;
}

/** @brief Read only an indexed record whose source has been proven for this mount. */
static bool Fee_ReadJob(const FeeType *obj)
{
    Fee_RunTimeType *run = obj->runtime;
    const Fee_BlockType *block = Fee_GetBlock(obj->sector, run->job->blockIdx);
    Fee_NotificationType event = FEE_JOBERRORNOTIFICATION;
    Fee_JobResultType result = FEE_JOB_RESULT_NOT_OK;

    if (block != NULL && block->info->phyAddr != NULL) {
        bool available = true;
        if (run->compareSector != NULL) {
            const Fee_ScanStep step = Fee_ScanRecoverySlot(obj, run->compareSector, block);
            if (step == FEE_SCAN_MORE) {
                return false;
            }
            available = step == FEE_SCAN_COMPLETE && run->compareRecord != NULL;
        }
        if (available) {
            const uint32_t bytes = FEE_BLOCKSIZE(block->cfg);
            uint8_t *record = run->job->dataBuffPtr;
            if (run->strictIndex) {
                record = obj->buff; /* Rejected recovery candidates never touch the caller's buffer. */
            }
            if (obj->flsMethod->read(block->info->phyAddr, record, bytes) != FLS_STATE_OK) {
                if (!run->strictIndex) {
                    result = FEE_JOB_RESULT_BL_INCONSISTENT;
                }
            } else if (run->compareSector == NULL || Fee_PeerRecordMatches(obj, block, record)) {
                result = FEE_JOB_RESULT_OK;
                if (run->strictIndex) {
                    memcpy(run->job->dataBuffPtr, record, bytes);
                    result = FEE_JOB_RESULT_RECOVERED;
                }
                event = FEE_JOBENDNOTIFICATION;
            }
        }
    } else if (!run->strictIndex) {
        result = FEE_JOB_RESULT_BL_INVALID;
    }
    run->jobResult = result;
    if (run->job->notificationPtr != NULL) {
        run->job->notificationPtr(event);
    }
    return true;
}

static bool Fee_WriteJob(const FeeType *obj)
{
    bool                 ret             = true;
    Fee_NotificationType notificationRet = FEE_JOBERRORNOTIFICATION;
    const Fee_BlockType *block;
    uint32_t             blocksize; /* UINT16_MAX logical bytes occupy 65536 aligned bytes. */
    Fee_AddressType      tempPhyAddr;

    /* Reset job processing status. */
    obj->runtime->jobResult = FEE_JOB_RESULT_NOT_OK;

    block = Fee_GetBlock(obj->sector, obj->runtime->job->blockIdx);

    if(NULL != block)
    {
        blocksize = FEE_BLOCKSIZE(block->cfg);

        /* First write the block data to the flash, ensure safe writing, and then write the block header information. */
        if(FLS_STATE_OK == obj->flsMethod->write(obj->runtime->activeSector->info->remAddr, obj->runtime->job->dataBuffPtr, blocksize))
        {
            tempPhyAddr          = block->info->phyAddr;
            Fee_BlockSetPhyAddr(block->info, obj->runtime->activeSector->info->remAddr);
            Fee_WriteBlockHeadInfo(block, block->info->phyAddr, obj->flsMethod->crc8, (uint8_t *)obj->buff);
            if(FLS_STATE_OK == obj->flsMethod->write(obj->runtime->activeSector->info->headInfoAddr, obj->buff, FEE_BLOCK_HEAD_INFO_SIZE))
            {
                obj->runtime->activeSector->info->headInfoAddr -= FEE_BLOCK_HEAD_INFO_SIZE;
                obj->runtime->jobResult = FEE_JOB_RESULT_OK;
                notificationRet         = FEE_JOBENDNOTIFICATION;
            }
            else
            {
                /* Keep reads on the last confirmed record. The failed header may be
                 * blank or torn: neither skip it nor program the same phrase twice. */
                block->info->phyAddr = tempPhyAddr;
                obj->runtime->activeSector->info->headInfoAddr = NULL;
            }
        }
        else
        {
            (void)obj->runtime->activeSector->info->remAddr;
        }
        obj->runtime->activeSector->info->remAddr += blocksize;
    }
    else
    {
        obj->runtime->jobResult = FEE_JOB_RESULT_BL_INVALID;
        notificationRet         = FEE_JOBENDNOTIFICATION;
    }

    /* Callback notification function. */
    if(obj->runtime->job->notificationPtr != NULL)
    {
        obj->runtime->job->notificationPtr(notificationRet);
    }
    return ret;
}

/** @brief Return the nonactive region of the validated two-region V1 layout. */
static const Fee_SectorConfigType *Fee_GcTarget(const FeeType *obj)
{
    const Fee_SectorConfigType *first = obj->sector->sectors;
    if (obj->runtime->activeSector == first) {
        return first + 1;
    }
    return first;
}

/** @brief Test exact V1 append geometry after preserving all live records, including the replaced key. */
static bool Fee_GcCanFit(const FeeType *obj, const Fee_BlockType *pending)
{
    const Fee_SectorConfigType *target = Fee_GcTarget(obj);
    uintptr_t budget = (uintptr_t)target->endAddr - (uintptr_t)target->startAddr;
    const unsigned reserve = 2U * FEE_SECTOR_HEAD_SIZE + FEE_BLOCK_HEAD_INFO_SIZE + Fee_BLOCK_WRITE_ALIGNED_SIZE;
    if (budget <= reserve) {
        return false;
    }
    budget -= reserve;
    for (unsigned i = 0U; i < obj->sector->blockSize; ++i) {
        const Fee_BlockType *key = &obj->sector->blocks[i];
        if (key->info->phyAddr == NULL) {
            continue;
        }
        const uint32_t bytes = FEE_BLOCKSIZE(key->cfg) + FEE_BLOCK_HEAD_INFO_SIZE;
        if (bytes >= budget) {
            return false;
        }
        budget -= bytes;
    }
    return budget > FEE_BLOCKSIZE(pending->cfg) + FEE_BLOCK_HEAD_INFO_SIZE;
}

/** @brief Set the terminal reason without erasing or publishing a partially copied map. */
static void Fee_GcFail(Fee_GcRuntimeType *gc, Fee_GcCopyStateType why)
{
    gc->state = why;
    gc->gcFsm = FEE_GC_ERROR;
}

/** @brief Copy one live key from its immutable source. The index encodes a local destination. */
static bool Fee_GcCopyRecord(const FeeType *obj, const Fee_BlockType *key)
{
    Fee_SectorInfoType *dst = obj->runtime->gcRuntime->backupSector->info;
    const uint32_t bytes = FEE_BLOCKSIZE(key->cfg);
    if (obj->flsMethod->read(key->info->phyAddr, obj->buff, bytes) != FLS_STATE_OK) {
        return false;
    }
    if (obj->flsMethod->write(dst->remAddr, obj->buff, bytes) != FLS_STATE_OK) {
        return false;
    }
    Fee_WriteBlockHeadInfo(key, dst->remAddr, obj->flsMethod->crc8, obj->buff);
    if (obj->flsMethod->write(dst->headInfoAddr, obj->buff, FEE_BLOCK_HEAD_INFO_SIZE) != FLS_STATE_OK) {
        return false;
    }
    dst->remAddr += bytes;
    dst->headInfoAddr -= FEE_BLOCK_HEAD_INFO_SIZE;
    return true;
}

/** @brief Verify one target index (or its terminal blank gap) against the exact expected key set. */
static void Fee_GcVerifyIndex(const FeeType *obj)
{
    Fee_GcRuntimeType *gc = obj->runtime->gcRuntime;
    const Fee_SectorConfigType *target = gc->backupSector;
    if (gc->blockCnt < obj->sector->blockSize) {
        const Fee_BlockType *key = &obj->sector->blocks[gc->blockCnt++];
        if (key->info->phyAddr == NULL) {
            return;
        }
        obj->runtime->compareRecord = NULL;
        const Fee_ScanStep step = Fee_ScanRecoverySlot(obj, target, key);
        if (step != FEE_SCAN_MORE || obj->runtime->compareRecord == NULL) {
            Fee_GcFail(gc, FEE_GC_STATE_COPY_ERROR);
            return;
        }
        gc->currentBlock = key;
        gc->verifiedBytes = 0U;
        gc->gcFsm = FEE_GC_VERIFY_DATA;
        return;
    }

    /* A non-null filter never publishes a live index. An extra slot or a hidden
     * nonblank byte is not an exact set, even when every expected key matched. */
    if (Fee_ScanRecoverySlot(obj, target, obj->sector->blocks) != FEE_SCAN_COMPLETE) {
        Fee_GcFail(gc, FEE_GC_STATE_COPY_ERROR);
        return;
    }
    Fee_InitEraseSector(obj->runtime->activeSector);
    obj->runtime->activeSector->info->status = FEE_SECTOR_UNUSED;
    gc->gcFsm = FEE_GC_ERASE_ACTIVESECTOR;
}

/** @brief Compare one bounded chunk of logical data (including an NVM CRC, excluding padding). */
static void Fee_GcVerifyData(const FeeType *obj)
{
    Fee_GcRuntimeType *gc = obj->runtime->gcRuntime;
    const Fee_BlockType *key = gc->currentBlock;
    uint8_t peer[32];
    const uint32_t offset = gc->verifiedBytes;
    uint32_t count = key->cfg->dataSize - offset;
    if (count > sizeof(peer)) {
        count = sizeof(peer);
    }
    if (obj->flsMethod->read(key->info->phyAddr + offset, obj->buff, count) != FLS_STATE_OK) {
        Fee_GcFail(gc, FEE_GC_STATE_READ_ERROR);
        return;
    }
    if (obj->flsMethod->read(obj->runtime->compareRecord + offset, peer, count) != FLS_STATE_OK) {
        Fee_GcFail(gc, FEE_GC_STATE_READ_ERROR);
        return;
    }
    if (memcmp(obj->buff, peer, count) != 0) {
        Fee_GcFail(gc, FEE_GC_STATE_COPY_ERROR);
        return;
    }
    gc->verifiedBytes += count;
    if (gc->verifiedBytes == key->cfg->dataSize) {
        gc->gcFsm = FEE_GC_VERIFY_INDEX;
    }
}

/** @brief Advance one foreground GC step. Return true only when ready to remount or stop. */
static bool Fee_GcJob(const FeeType *obj)
{
    Fee_GcRuntimeType *gc = obj->runtime->gcRuntime;
    const Fee_SectorConfigType *target = gc->backupSector;
    switch (gc->gcFsm) {
    case FEE_GC_INIT:
        target = Fee_GcTarget(obj);
        gc->backupSector = target;
        /* A changed/uncertain spare is not garbage that this job may erase. */
        if (target->info->status != FEE_SECTOR_ERASE) {
            Fee_GcFail(gc, FEE_GC_STATE_ERASE_BACKUP_SECTOR_ERROR);
            break;
        }
        if (Fee_ProbeSectorBlank(target, obj->flsMethod) != FLS_STATE_OK) {
            Fee_GcFail(gc, FEE_GC_STATE_ERASE_BACKUP_SECTOR_ERROR);
            break;
        }
        Fee_SectorInitInfo(target);
        target->info->status = FEE_SECTOR_UNUSED;
        Fee_SectorWriteInitMark(target, obj->flsMethod, obj->buff, FEE_MARK_GC_TRANSFER);
        gc->gcFsm = FEE_GC_START;
        break;
    case FEE_GC_START:
        Fee_SectorWriteStartHandMark(target, obj->flsMethod, obj->buff, FEE_MARK_GC_TRANSFER);
        gc->blockCnt = 0U;
        gc->gcFsm = FEE_GC_COPY;
        break;
    case FEE_GC_COPY:
        if (gc->blockCnt < obj->sector->blockSize) {
            const Fee_BlockType *key = &obj->sector->blocks[gc->blockCnt++];
            if (key->info->phyAddr == NULL) {
                break;
            }
            if (!Fee_GcCopyRecord(obj, key)) {
                Fee_GcFail(gc, FEE_GC_STATE_COPY_ERROR);
            }
            break;
        }
        Fee_SectorWriteEndHandMark(target, obj->flsMethod, obj->buff, FEE_MARK_GC_TRANSFER);
        if (target->info->errors != FEE_SECTOR_NOT_ERROR) {
            Fee_GcFail(gc, FEE_GC_STATE_COPY_ERROR);
            break;
        }
        if (!Fee_ConfirmGcEnd(obj, target)) {
            Fee_GcFail(gc, FEE_GC_STATE_COPY_ERROR);
            break;
        }
        /* Discard writer cursors. Replay independently from physical V1 boundaries. */
        target->info->remAddr = target->startAddr + FEE_SECTOR_HEAD_SIZE;
        target->info->searchAddr = FEE_SECTOR_BACKUP_HEAD_ADDR(target) - FEE_BLOCK_HEAD_INFO_SIZE;
        gc->blockCnt = 0U;
        gc->gcFsm = FEE_GC_VERIFY_INDEX;
        break;
    case FEE_GC_VERIFY_INDEX:
        Fee_GcVerifyIndex(obj);
        break;
    case FEE_GC_VERIFY_DATA:
        Fee_GcVerifyData(obj);
        break;
    case FEE_GC_ERASE_ACTIVESECTOR:
        Fee_EraseSector(obj->runtime->activeSector, obj->flsMethod);
        if (obj->runtime->activeSector->info->errors != FEE_SECTOR_NOT_ERROR) {
            Fee_GcFail(gc, FEE_GC_STATE_ERASE_ACTIVE_SECTOR_ERROR);
        } else if (obj->runtime->activeSector->info->status == FEE_SECTOR_ERASE) {
            if (Fee_ProbeSectorBlank(obj->runtime->activeSector, obj->flsMethod) == FLS_STATE_OK) {
                gc->gcFsm = FEE_GC_FINISH;
            } else {
                Fee_GcFail(gc, FEE_GC_STATE_ERASE_ACTIVE_SECTOR_ERROR);
            }
        }
        break;
    case FEE_GC_FINISH:
        Fee_SectorWriteEnableSectorMark(target, obj->flsMethod, obj->buff, FEE_MARK_GC_TRANSFER);
        if (target->info->errors == FEE_SECTOR_NOT_ERROR) {
            Fee_SectorFillHeadInfo(target, obj->flsMethod, obj->buff);
        }
        if (target->info->errors != FEE_SECTOR_NOT_ERROR) {
            Fee_GcFail(gc, FEE_GC_STATE_WRITE_ENA_MARK_ERROR);
        }
        return true;
    case FEE_GC_ERROR:
        return true;
    default:
        Fee_GcFail(gc, FEE_GC_STATE_UNKNOW_ERROR);
        return true;
    }
    if (gc->gcFsm != FEE_GC_ERROR && target->info->errors != FEE_SECTOR_NOT_ERROR) {
        Fee_GcFail(gc, FEE_GC_STATE_COPY_ERROR);
    }
    return false;
}

static uint16_t Fee_SearchBlock(const Fee_SectorType *obj, uint16_t blockNumber)
{
    uint16_t retBlock       = FEE_INVALID_BLOCK_INDEX;
    uint16_t blockStartIdx  = 0;
    uint16_t blockMiddleIdx = (obj->blockSize - 1) / 2;
    uint16_t blockEndIdx    = obj->blockSize - 1;
    bool     finishFlag     = false;

    while(false == finishFlag)
    {
        /* If the current block and the input block are the same. */
        if(Fee_BlockCheckBlockNumber(obj->blocks[blockMiddleIdx].cfg, blockNumber))
        {
            /* Returns the index of the block. */
            retBlock   = blockMiddleIdx;
            finishFlag = true;
        }
        else
        {
            /* Currently, there are only two or fewer blocks left that are not found, then check the other block. */
            if((blockEndIdx - blockStartIdx) <= 1)
            {
                finishFlag = true;
                if(Fee_BlockCheckBlockNumber(obj->blocks[blockEndIdx].cfg, blockNumber))
                {
                    retBlock = blockEndIdx;
                }
            }
            else
            {
                /* In descending order, first determine whether it is in the right range, */
                /* and then check whether it is in the left range. */
                if(obj->blocks[blockMiddleIdx].cfg->number < blockNumber)
                {
                    blockStartIdx = blockMiddleIdx + 1;
                }
                else
                {
                    blockEndIdx = blockMiddleIdx - 1;
                }

                /* Calculate Median. */
                blockMiddleIdx = blockEndIdx + blockStartIdx;
                blockMiddleIdx /= 2;
            }
        }
    }
    return retBlock;
}
