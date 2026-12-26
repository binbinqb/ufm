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
 * @file    flash_ftfc_cvm0146.h
 * @brief   Private checked DFlash command interface for flash_cvm0146.c.
 * @details Not an application or vendor SDK API.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
#ifndef FLASH_FTFC_CVM0146_H
#define FLASH_FTFC_CVM0146_H

#include "drivers/flash/flash_drv.h"

/** @brief Select a section probe or retry erase for the sole foreground owner. */
typedef enum {
	FTFC_DF_PROBE,
	FTFC_DF_ERASE_SECTOR
} ftfc_operation_t;

/** @brief Result of a checked operation, not an assertion about older records. */
typedef enum {
	FTFC_DF_OK, FTFC_DF_NOT_BLANK, FTFC_DF_INVALID,
	FTFC_DF_BUSY, FTFC_DF_ACCESS, FTFC_DF_PROTECTED,
	FTFC_DF_ECC_CORRECTED, FTFC_DF_ECC_UNCORRECTABLE,
	FTFC_DF_PRIOR_ECC_CORRECTED, FTFC_DF_PRIOR_ECC_UNCORRECTABLE,
	FTFC_DF_IO, FTFC_DF_VERIFY,
	FTFC_DF_OUTCOME_UNKNOWN, FTFC_DF_QUARANTINED
} ftfc_result_t;

/**
 * @brief Probe an aligned section within one sector, or erase one aligned sector.
 * @param[in] obj Initialized CVM controller, owned by one foreground caller.
 * @param[in] operation PROBE or ERASE_SECTOR; erase uses the RETRY mode.
 * @param[in] addr DFlash address.
 * @param[in] bytes Positive aligned span in bytes.
 * @return A definite observation, prelaunch refusal, or an unknown launched outcome.
 */
ftfc_result_t ftfc_section_checked(FlashDrvType *obj,
	ftfc_operation_t operation, uint32_t addr, uint32_t bytes);

/**
 * @brief Check ECC, copy and compare one programmed 8-byte phrase.
 * @param[in] obj Initialized controller.
 * @param[in] addr Aligned nonblank phrase.
 * @param[out] data Eight bytes; invalid on failure.
 * @return OK only after a successful byte comparison and ECC checks.
 */
ftfc_result_t ftfc_read_checked(FlashDrvType *obj,
	uint32_t addr, uint8_t data[FLASHDRV_PHRASE_SIZE]);

/**
 * @brief Program a previously proven blank phrase, then separately compare it.
 * @param[in] obj Initialized controller.
 * @param[in] addr Aligned erased phrase.
 * @param[in] data Eight bytes, stable until return.
 * @return OK only after confirmation; failure does not undo programming.
 */
ftfc_result_t ftfc_program_checked(FlashDrvType *obj,
	uint32_t addr, const uint8_t data[FLASHDRV_PHRASE_SIZE]);

/** @brief Sticky timeout identity plus one passive FSTAT sample; complete does not mean success. */
typedef struct {
	uint32_t address;
	uint32_t status;
	uint8_t opcode;
	bool complete;
	bool suspended;
} ftfc_timeout_t;

/**
 * @brief Observe the first timed-out command without clearing errors or issuing a command.
 * @param[in] obj Single initialized controller.
 * @param[out] observation Written only while quarantined.
 * @return True if an observation was available; never releases quarantine.
 */
bool ftfc_observe_timeout(const FlashDrvType *obj, ftfc_timeout_t *observation);

#endif
