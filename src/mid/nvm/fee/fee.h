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
 * @file    fee.h
 * @brief   Queue foreground FEE reads and writes and observe their status.
 * @author  binbina <qingbinjia@qq.com> (UFM changes)
 */
#ifndef _FEE_H_
#define _FEE_H_

/*! \brief Contains public interface to various functions related
 *         to the FEE (Flash EEPROM Emulation) module
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "fee_types.h"
#include "fee_extra.h"
#include "fee_version.h"

/*! \addtogroup Flash EEPROM Emulation
 *  @{
 */

#ifdef __cplusplus
extern "C" {
#endif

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
 * the function prototypes
 ******************************************************************************/

/*! \brief Configures the FEE driver
 *
 * This function configures the FEE driver
 *
 * \param[in] obj : pointer to FEE driver instance
 */
extern void Fee_Configure(const FeeType *obj);

/*! \brief Main function of FEE driver
 *
 * This function is the main process of running the FEE driver
 *
 * \param[in] obj : pointer to FEE driver instance
 */
extern void Fee_MainFunction(const FeeType *obj);

/**
 * @brief Queue a full-record read on a mounted FEE instance; partial reads are not supported.
 * @param[in] obj Foreground-owned instance.
 * @param[in] blockNumber Configured physical block.
 * @param[in] blockOffset Must be zero for every mount mode.
 * @param[out] dataBuffer Non-null buffer for the entire 8-byte-aligned record size;
 *             keep it valid until completion; its contents are not usable on job failure.
 * @param[in] notificationPtr Optional completion callback.
 * @return FEE_RETURN_OK means queued. A rejected call does not read media or change the buffer.
 */
extern Fee_ReturnType Fee_Read(const FeeType *obj, uint16_t blockNumber, uint16_t blockOffset, uint8_t *dataBuffer, NotificationPtrType notificationPtr);

/*! \brief Write the data to FEE
 *
 * An index error closes appends. Reconfiguration only reopens a proven erased gap;
 * otherwise reads use the confirmed prefix and writes remain refused, even if idle.
 * FEE_RETURN_OK means queued, not durable. A rejected request has no callback.
 * Insufficient room may start GC, but the request itself is not queued. Retry after
 * GC returns idle. Status is GC as soon as its system job owns the gate, before
 * the next foreground tick. If even a compacted spare cannot fit, no GC runs and
 * Fee_GetJobResult reports FEE_JOB_RESULT_FULL. Other smaller keys may still fit.
 *
 * \param[in] obj : pointer to FEE driver instance
 * \param[in] blockNumber : block number to write
 * \param[in] dataBuffer : pointer to the data buffer to write
 * \param[in] notificationPtr : pointer to the notification callback function
 */
extern Fee_ReturnType Fee_Write(const FeeType *obj, uint16_t blockNumber, uint8_t *dataBuffer, NotificationPtrType notificationPtr);

/*! \brief Cancel the newest request
 *
 * This function cancels the newest request in the request buffer
 *
 * \param[in] obj : pointer to FEE driver instance
 */
extern Fee_ReturnType Fee_Cancel(const FeeType *obj);

/*! \brief Get the prev job result
 *
 * This function gets the prev job result of block
 *
 * \param[in] obj : pointer to FEE driver instance
 */
extern Fee_JobResultType Fee_GetJobResult(const FeeType *obj);

/*! \brief Get the current running status
 *
 * This function gets the current running status of FEE
 *
 * \param[in] obj : pointer to FEE driver instance
 */
extern Fee_StatusType Fee_GetStatus(const FeeType *obj);

/*! \brief Get the version information of this driver
 *
 * This function gets the version information of this driver.
 *
 * \param[out] versionInfoPtr : pointer to the version object
 */
extern void Fee_GetVersionInfo(Fee_VersionInfoType *versionInfoPtr);

#ifdef __cplusplus
}
#endif /* extern "C" */

/*! @}*/

#endif /* _FEE_H_ */
