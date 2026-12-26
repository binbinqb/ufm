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
 * @file    flash_ftfc_cvm0146.c
 * @brief   Execute checked DFlash commands through the sole UFM FTFC owner.
 * @details CVM0146 only; no ISR submission. A launched timeout quarantines
 *          the controller until a new system lifetime.
 * @note    Derived from the UFM checked extension of the CVA SDK.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
/*
 * flash_cvm0146.c
 *   -> ftfc_section_checked() : Read1s or retry erase
 *   -> ftfc_read_checked()   : ECC preflight -> AHB read -> compare
 *   -> ftfc_program_checked(): program -> compare
 *   -> ftfc_observe_timeout(): passive status only
 *
 * Each command: callers run ftfc_prepare(), fill remaining FCCOB parameters, then call ftfc_run().
 * READY -> IN_FLIGHT -> READY or QUARANTINED.
 * Late terminal status does not restore READY or publish success.
 */
#include "flash_ftfc_cvm0146.h"
#include "ftfc_reg.h"
#include "CVM014x_features.h"

#include <stddef.h>
#include <string.h>

/* Read a coherent FSTAT word. Register-model tests substitute this read only. */
#ifndef FTFC_READ_FSTAT
#define FTFC_READ_FSTAT(reg) ((reg)->FSTAT)
#endif

#ifndef FLASHDRV_CHECKED_POLL_LIMIT
#define FLASHDRV_CHECKED_POLL_LIMIT (1000000UL) /**< @brief Finite MMIO poll count, not a time budget. */
#endif
#if FLASHDRV_CHECKED_POLL_LIMIT < 1 || FLASHDRV_CHECKED_POLL_LIMIT > 0xffffffffUL
#error Invalid checked FTFC polling budget
#endif
enum {
	FTFC_READY,
	FTFC_IN_FLIGHT,
	FTFC_QUARANTINED
};

/* One foreground owner; neither ISR nor callback may submit commands. */
static uint8_t dflash_owner;
static uint32_t timed_out_addr;
static uint8_t timed_out_opcode;

bool ftfc_observe_timeout(const FlashDrvType *obj, ftfc_timeout_t *observation)
{
	if (dflash_owner != FTFC_QUARANTINED || obj == NULL || obj->reg == NULL || observation == NULL) {
		return false;
	}
	uint32_t status = FTFC_READ_FSTAT(obj->reg);
	observation->address = timed_out_addr;
	observation->opcode = timed_out_opcode;
	observation->status = status;
	observation->suspended = FtfcReg_GetFcnfgErsSus(obj->reg) != 0U;
	observation->complete = (status & FTFC_FSTAT_CCIF_MASK) != 0U &&
		(status & FTFC_FSTAT_FL_DONE_MASK) != 0U &&
		(status & FTFC_FSTAT_FL_ERRF_MASK) == 0U && !observation->suspended;
	return true;
}

static ftfc_result_t ftfc_errors(uint32_t status)
{
	if ((status & FTFC_FSTAT_ACCERR_MASK) != 0U) {
		return FTFC_DF_ACCESS;
	}
	if ((status & FTFC_FSTAT_PVIOL_MASK) != 0U) {
		return FTFC_DF_PROTECTED;
	}
	if ((status & (FTFC_FSTAT_FTFC_DEDF_MASK | FTFC_FSTAT_AHB_DEDF_MASK)) != 0U) {
		return FTFC_DF_ECC_UNCORRECTABLE;
	}
	if ((status & (FTFC_FSTAT_FTFC_SECF_MASK | FTFC_FSTAT_AHB_SECF_MASK)) != 0U) {
		return FTFC_DF_ECC_CORRECTED;
	}
	if ((status & (FTFC_FSTAT_FL_ERRF_MASK | FTFC_FSTAT_RDCOLERR_MASK | FTFC_FSTAT_RSPERR_MASK)) != 0U) {
		return FTFC_DF_IO;
	}
	return FTFC_DF_OK;
}

/* Check sticky evidence both before configuring FCCOB and just before launch. */
static ftfc_result_t ftfc_gate(const FlashDrvType *obj, uint32_t prior)
{
	if (FtfcReg_GetFcnfgCcifIE(obj->reg) != 0U || FtfcReg_GetFcnfgErsSus(obj->reg) != 0U) {
		return FTFC_DF_BUSY;
	}
	if ((prior & FTFC_FSTAT_FL_ERRF_MASK) != 0U) {
		return FTFC_DF_IO;
	}
	if ((prior & FTFC_FSTAT_FL_DONE_MASK) == 0U) {
		return FTFC_DF_BUSY;
	}
	if ((prior & FTFC_FSTAT_CCIF_MASK) == 0U) {
		return FTFC_DF_BUSY;
	}
	if ((prior & (FTFC_FSTAT_FTFC_DEDF_MASK | FTFC_FSTAT_AHB_DEDF_MASK)) != 0U) {
		return FTFC_DF_PRIOR_ECC_UNCORRECTABLE;
	}
	if ((prior & (FTFC_FSTAT_FTFC_SECF_MASK | FTFC_FSTAT_AHB_SECF_MASK)) != 0U) {
		return FTFC_DF_PRIOR_ECC_CORRECTED;
	}
	if ((prior & (FTFC_FSTAT_RSPERR_MASK | FTFC_FSTAT_RDCOLERR_MASK)) != 0U) {
		return FTFC_DF_IO;
	}
	if (obj->eeevld || (prior & FTFC_FSTAT_EEEVLD_MASK) != 0U) {
		return FTFC_DF_ACCESS;
	}
	return FTFC_DF_OK;
}

/* Check preconditions first. A request rejected here leaves FCCOB and W1C untouched. */
static ftfc_result_t ftfc_prepare(FlashDrvType *obj, uint32_t addr,
	uint32_t bytes, FlashDrv_Opcmd_t opcode)
{
	uint32_t offset;
	if (obj == NULL || obj->reg == NULL || bytes == 0U) {
		return FTFC_DF_INVALID;
	}
	if (obj->dflashbase != 0x10020000UL - FEATURE_DFLASH_SIZE) {
		return FTFC_DF_INVALID;
	}
	if (addr < obj->dflashbase || (addr % FLASHDRV_PHRASE_SIZE) != 0U) {
		return FTFC_DF_INVALID;
	}
	offset = addr - obj->dflashbase;
	if (offset >= FEATURE_DFLASH_SIZE || bytes > FEATURE_DFLASH_SIZE - offset) {
		return FTFC_DF_INVALID;
	}
	if (offset >= obj->dflashsize || bytes > obj->dflashsize - offset) {
		return FTFC_DF_INVALID;
	}
	if (dflash_owner == FTFC_QUARANTINED) {
		return FTFC_DF_QUARANTINED;
	}
	if (dflash_owner == FTFC_IN_FLIGHT) {
		return FTFC_DF_BUSY;
	}
	uint32_t prior = FTFC_READ_FSTAT(obj->reg);
	ftfc_result_t result = ftfc_gate(obj, prior);
	if (result != FTFC_DF_OK) {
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
	return FTFC_DF_OK;
}

static ftfc_result_t ftfc_run(FlashDrvType *obj,
	uint32_t addr, FlashDrv_Opcmd_t opcode, bool ecc_probe)
{
	uint32_t remaining = FLASHDRV_CHECKED_POLL_LIMIT;
	uint32_t before_launch = FTFC_READ_FSTAT(obj->reg);
	ftfc_result_t gate = ftfc_gate(obj, before_launch);
	if (gate != FTFC_DF_OK) {
		return gate;
	}
	/* Recheck command-owned W1C bits. MGSTAT0 belongs to the preceding command. */
	gate = ftfc_errors(before_launch);
	if (gate != FTFC_DF_OK) {
		return gate;
	}
	dflash_owner = FTFC_IN_FLIGHT;
	FtfcReg_SetFstatCcif(obj->reg, 1U);
	while (remaining > 0U) {
		if (FtfcReg_GetFstatCcif(obj->reg) != 0U) {
			const uint32_t status = FTFC_READ_FSTAT(obj->reg);
			/* A suspended erase also asserts CCIF. Do not resume or report it as complete. */
			if (FtfcReg_GetFcnfgErsSus(obj->reg) != 0U ||
				(status & (FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_FL_ERRF_MASK)) != FTFC_FSTAT_FL_DONE_MASK) {
				break;
			}
			dflash_owner = FTFC_READY;
			ftfc_result_t result = ftfc_errors(status);
			if (result != FTFC_DF_OK || (status & FTFC_FSTAT_MGSTAT0_MASK) == 0U) {
				return result;
			}
			if (opcode == FLASHDRV_OPCMD_SCTRD1S) {
				return FTFC_DF_NOT_BLANK;
			}
			/* PRSCHK against FF is an ECC preflight, not a comparison with requested data. */
			if (opcode == FLASHDRV_OPCMD_PRSCHK && ecc_probe) {
				return FTFC_DF_OK;
			}
			return FTFC_DF_VERIFY;
		}
		--remaining;
	}
	timed_out_addr = addr;
	timed_out_opcode = (uint8_t)opcode;
	dflash_owner = FTFC_QUARANTINED;
	return FTFC_DF_OUTCOME_UNKNOWN;
}

ftfc_result_t ftfc_section_checked(FlashDrvType *obj,
	ftfc_operation_t operation, uint32_t addr, uint32_t bytes)
{
	FlashDrv_Opcmd_t opcode;
	uint8_t parameter;
	ftfc_result_t result;
	if (operation == FTFC_DF_PROBE) {
		if (bytes == 0U || bytes % FLASHDRV_PHRASE_SIZE != 0U ||
			bytes > FLASHDRV_DFLASH_SECTOR_SIZE - (addr % FLASHDRV_DFLASH_SECTOR_SIZE)) {
			return FTFC_DF_INVALID;
		}
		opcode = FLASHDRV_OPCMD_SCTRD1S;
		parameter = (uint8_t)(bytes / FLASHDRV_PHRASE_SIZE - 1U);
	} else if (operation == FTFC_DF_ERASE_SECTOR) {
		if (bytes != FLASHDRV_DFLASH_SECTOR_SIZE || addr % FLASHDRV_DFLASH_SECTOR_SIZE != 0U) {
			return FTFC_DF_INVALID;
		}
		opcode = FLASHDRV_OPCMD_SCTERS;
		parameter = (uint8_t)FLASHDRV_SCTERS_RETRY;
	} else {
		return FTFC_DF_INVALID;
	}
	result = ftfc_prepare(obj, addr, bytes, opcode);
	if (result != FTFC_DF_OK) {
		return result;
	}
	FtfcReg_SetFccob(obj->reg, 5U, parameter);
	return ftfc_run(obj, addr, opcode, false);
}

static ftfc_result_t ftfc_compare(FlashDrvType *obj, uint32_t addr,
	const uint8_t *expected)
{
	ftfc_result_t result = ftfc_prepare(obj, addr,
		FLASHDRV_PHRASE_SIZE, FLASHDRV_OPCMD_PRSCHK);
	if (result != FTFC_DF_OK) {
		return result;
	}
	for (uint8_t i = 0; i < FLASHDRV_PHRASE_SIZE; ++i) {
		uint8_t value = 0xffU;
		if (expected != NULL) {
			value = expected[i];
		}
		FtfcReg_SetFccob(obj->reg, (uint8_t)(5U + i), value);
	}
	return ftfc_run(obj, addr, FLASHDRV_OPCMD_PRSCHK, expected == NULL);
}

ftfc_result_t ftfc_read_checked(FlashDrvType *obj,
	uint32_t addr, uint8_t data[FLASHDRV_PHRASE_SIZE])
{
	ftfc_result_t result;
	if (data == NULL) {
		return FTFC_DF_INVALID;
	}
	result = ftfc_compare(obj, addr, NULL);
	if (result != FTFC_DF_OK) {
		return result;
	}
	/* One 8-byte phrase, two aligned 32-bit AHB reads. Observe AHB faults before the next W1C. */
	const volatile uint32_t *source = (const volatile uint32_t *)(uintptr_t)addr;
	uint32_t words[FLASHDRV_PHRASE_SIZE / sizeof(uint32_t)];
	words[0] = source[0];
	words[1] = source[1];
	result = ftfc_errors(FTFC_READ_FSTAT(obj->reg));
	if (result != FTFC_DF_OK) {
		return result;
	}
	memcpy(data, words, sizeof(words));
	return ftfc_compare(obj, addr, data);
}

ftfc_result_t ftfc_program_checked(FlashDrvType *obj,
	uint32_t addr, const uint8_t data[FLASHDRV_PHRASE_SIZE])
{
	ftfc_result_t result;
	if (data == NULL) {
		return FTFC_DF_INVALID;
	}
	result = ftfc_prepare(obj, addr, FLASHDRV_PHRASE_SIZE, FLASHDRV_OPCMD_PRSPGM);
	if (result != FTFC_DF_OK) {
		return result;
	}
	FtfcReg_SetFccob(obj->reg, 5U, 1U);
	for (uint8_t i = 0; i < FLASHDRV_PHRASE_SIZE; ++i) {
		FtfcReg_SetFccob(obj->reg, (uint8_t)(6U + i), data[i]);
	}
	result = ftfc_run(obj, addr, FLASHDRV_OPCMD_PRSPGM, false);
	if (result != FTFC_DF_OK) {
		return result;
	}
	return ftfc_compare(obj, addr, data);
}
