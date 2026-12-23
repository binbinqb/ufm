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

#ifndef _NVM_H_
#define _NVM_H_

/*! \brief Contains public interface to various functions related
 *         to the NVM (NVRAM Manager) module
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "nvm_types.h"
#include "nvm_version.h"

/*! \addtogroup NVRAM Manager
 *  @{
 */

#ifdef __cplusplus
extern "C" {
#endif

/*******************************************************************************
 * the defines
 ******************************************************************************/
/*! \brief Macro for the value range of the nvm module dataset section.
 */
#ifndef NVM_DATASET_SELECTION_BITS
#define NVM_DATASET_SELECTION_BITS              (4)
#endif

/*! \brief Macro for masking the value range of the nvm module dataset section.
 */
#define NVM_DATASET_SELECTION_MASK              ((1 << NVM_DATASET_SELECTION_BITS) - 1)

/*! \brief Macro for masking the value range of the nvm module dataset section.
 */
#define NVM_NUMBER_SELECTION_MASK               (~NVM_DATASET_SELECTION_MASK)

/*! \brief Macro for NVM module to obtain block id field in blocknumber.
 */
#define NVM_GET_BLOCKNUMBER(blockNumber)        (blockNumber & NVM_NUMBER_SELECTION_MASK)

/*! \brief NVM module obtains macro for dataset field in blocknumber.
 */
#define NVM_GET_BLOCKDATASETNUMBER(blockNumber) (blockNumber & NVM_DATASET_SELECTION_MASK)

/*******************************************************************************
 * the typedefs
 ******************************************************************************/

/*******************************************************************************
 * the globals
 ******************************************************************************/

/*******************************************************************************
 * the function prototypes
 ******************************************************************************/

/*! \brief Configures the NVM driver
 *
 * This function configures the NVM driver
 *
 * \param[in] obj : pointer to NVM driver instance
 */
extern void Nvm_Configure(const NvmType *obj);

/*! \brief Main function of NVM driver
 *
 * This function is the main process of running the NVM driver
 *
 * \param[in] obj : pointer to NVM driver instance
 */
extern void Nvm_MainFunction(const NvmType *obj);

/*! \brief Read the data from NVM
 *
 * This function reads the data from NVM with given parameters
 *
 * \param[in] obj : pointer to NVM driver instance
 * \param[in] block : block to read
 * \param[out] dataBuffer : pointer to the result data buffer
 * \param[in] notificationPtr : pointer to the notification callback function
 */
extern Nvm_ReturnType Nvm_Read(const NvmType *obj, uint16_t blockNumber, uint8_t *dataBuffer);

/*! \brief Read the all block data to NVM
 *
 * This function reads the data from NVM with given parameters
 *
 * \param[in] obj : pointer to NVM driver instance
 */
extern Nvm_ReturnType Nvm_ReadAll(const NvmType *obj);

/**
 * @brief Queue a single-block write; acceptance is not media confirmation.
 * @param[in] obj Configured NVM instance.
 * @param[in] blockNumber Block and dataset identifier.
 * @param[in] dataBuffer Caller-owned payload; do not alias NVM scratch or modify it before completion.
 * @return NVM_RETURN_OK if queued, not completed. Until Write_Entry runs, the previous
 *         block status can remain visible; serialize requests to observe their completion.
 * @note An immediate write checks the stored CRC when configured and compares every
 *       payload byte to the request. A failed readback does not roll back the medium.
 *       Deferred writes update RAM only.
 */
extern Nvm_ReturnType Nvm_Write(const NvmType *obj, uint16_t blockNumber, uint8_t *dataBuffer);

/**
 * @brief Queue a flush of eligible NORMAL-block RAM mirrors.
 * @param[in] obj Configured NVM instance.
 * @return NVM_RETURN_OK if queued. Each selected dataset reports its own FEE write result;
 *         this operation does not read the medium back.
 */
extern Nvm_ReturnType Nvm_WriteAll(const NvmType *obj);

/*! \brief Erase NVM Block
 *
 * This function Erase NVM Block with given parameters
 *
 * \param[in] obj : pointer to FEE driver instance
 * \param[in] blockNumber : block to write
 */
extern Nvm_ReturnType Nvm_Erase(const NvmType *obj, uint16_t blockNumber);

/*! \brief Erase NVM All Block
 *
 * This function Erase NVM All Block with given parameters
 *
 * \param[in] obj : pointer to FEE driver instance
 */
extern Nvm_ReturnType Nvm_EraseAll(const NvmType *obj);

/*! \brief Get Nvm Status
 *
 * This function Get NVM module status with given parameters
 *
 * \param[in] obj : pointer to FEE driver instance
 */
extern Nvm_stateType Nvm_GetStatus(const NvmType *obj);

/*! \brief Cancel Nvm Job
 *
 * This function Cancel NVM Queue Last Job
 *
 * \param[in] obj : pointer to FEE driver instance
 */
extern void Nvm_CancelJob(const NvmType *obj);

/**
 * @brief Read the current result for a block/dataset, not a per-request completion token.
 * @param[in] obj Configured NVM instance.
 * @param[in] blockNumber Block and dataset identifier.
 * @return Block status; NVM_REQ_ERROR for an invalid identifier.
 */
extern Nvm_BlockState Nvm_GetBlockStatus(const NvmType *obj, uint16_t blockNumber);

/*! \brief Get the version information of this driver
 *
 * This function gets the version information of this driver.
 *
 * \param[out] versionInfoPtr : pointer to the version object
 */
extern void Nvm_GetVersionInfo(Nvm_VersionInfoType *versionInfoPtr);

#ifdef __cplusplus
}
#endif /* extern "C" */

/*! @}*/

#endif /* _NVM_H_ */
