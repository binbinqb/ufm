/**
 * @file    flash_cvm0146.c
 * @brief   Validate DFlash regions and turn FTFC observations into byte operations.
 * @details Foreground only. Record ownership and permission to erase belong to the caller.
 * @author  binbina <qingbinjia@qq.com>
 */
/*
 * Legacy flash_Read/Write/is_blank/Erase use the physical window; new callers pass their region.
 * flash_program -> flash_probe before programming; then FlashDrv_DFlashProgramChecked per phrase.
 * flash_read_checked -> flash_probe per phrase; only nonblank phrases take the SDK ECC/read path.
 * flash_erase_sector -> flash_probe; only proven nonblank triggers erase; probe again before OK.
 * The SDK owns command launch and quarantine. No UFM retry or late publication of success.
 */
#include "ulp/flash.h"
#include <string.h>

#define PHRASE_BYTES FLASHDRV_PHRASE_SIZE /**< @brief DFlash programming unit in bytes. */

#if FLASH_PAGE_SZ != FLASHDRV_DFLASH_SECTOR_SIZE || FLASH_BYTES != FEATURE_DFLASH_SIZE
#error Check CVM0146 DFlash geometry
#endif

/* For the historical raw driver API, not a product's FEE allocation. */
static const flash_region_t physical_window = { CVM_DFLASH_BASE, FLASH_BYTES };

int flash_page_get_size(int page)
{
	if ((unsigned)page >= FLASH_PAGES) {
		return 0;
	}
	return FLASH_PAGE_SZ;
}

int flash_get_size(void)
{
	return FLASH_BYTES;
}

int flash_get_page(int addr)
{
	unsigned offset = (unsigned)addr - CVM_DFLASH_BASE;
	if (offset >= FLASH_BYTES) {
		return -1;
	}
	return (int)(offset / FLASH_PAGE_SZ);
}

int flash_get_addr(int page)
{
	if (flash_page_get_size(page) == 0) {
		return -1;
	}
	return (int)(CVM_DFLASH_BASE + (unsigned)page * FLASH_PAGE_SZ);
}

/* Subtract only after checking the lower bound; never form an unchecked end address. */
static bool contains(const flash_region_t *region, uintptr_t addr, size_t bytes)
{
	if (bytes == 0 || addr < region->start) {
		return false;
	}
	uintptr_t offset = addr - region->start;
	return offset < region->bytes && bytes <= region->bytes - offset;
}

static bool allowed(const flash_region_t *region, uintptr_t addr, size_t bytes)
{
	if (region == NULL || region->start % FLASH_PAGE_SZ != 0 || region->bytes % FLASH_PAGE_SZ != 0) {
		return false;
	}
	if (!contains(&physical_window, region->start, region->bytes)) {
		return false;
	}
	return contains(region, addr, bytes);
}

static flash_result_t command_result(FlashDrv_DFlashResult status)
{
	switch (status) {
	case FLASHDRV_DF_OK:              return FLASH_OK;
	case FLASHDRV_DF_INVALID:         return FLASH_INVALID;
	case FLASHDRV_DF_BUSY:            return FLASH_BUSY;
	case FLASHDRV_DF_ACCESS:          return FLASH_ACCESS;
	case FLASHDRV_DF_PROTECTED:       return FLASH_PROTECTED;
	case FLASHDRV_DF_ECC_CORRECTED:           return FLASH_ECC_CORRECTED;
	case FLASHDRV_DF_ECC_UNCORRECTABLE:       return FLASH_ECC_UNCORRECTABLE;
	case FLASHDRV_DF_PRIOR_ECC_CORRECTED:     return FLASH_PRIOR_ECC_CORRECTED;
	case FLASHDRV_DF_PRIOR_ECC_UNCORRECTABLE: return FLASH_PRIOR_ECC_UNCORRECTABLE;
	case FLASHDRV_DF_VERIFY:          return FLASH_VERIFY;
	case FLASHDRV_DF_OUTCOME_UNKNOWN: return FLASH_OUTCOME_UNKNOWN;
	case FLASHDRV_DF_QUARANTINED:     return FLASH_QUARANTINED;
	default:                          return FLASH_IO;
	}
}

flash_result_t flash_probe(const flash_region_t *region, uintptr_t addr,
		size_t bytes, flash_blank_t *blank)
{
	flash_blank_t observed = FLASH_BLANK;
	if (!allowed(region, addr, bytes) || blank == NULL) {
		return FLASH_INVALID;
	}
	if (addr % PHRASE_BYTES != 0 || bytes % PHRASE_BYTES != 0) {
		return FLASH_INVALID;
	}
	while (bytes > 0) {
		size_t segment = FLASH_PAGE_SZ - addr % FLASH_PAGE_SZ;
		if (segment > bytes) {
			segment = bytes;
		}
		FlashDrv_DFlashResult status = FlashDrv_DFlashSectionChecked(&cvm_mcu.flashDrv,
				FLASHDRV_DF_PROBE, (uint32_t)addr, (uint32_t)segment);
		if (status == FLASHDRV_DF_NOT_BLANK) {
			observed = FLASH_NONBLANK;
		} else if (status != FLASHDRV_DF_OK) {
			return command_result(status);
		}
		addr += segment;
		bytes -= segment;
	}
	*blank = observed;
	return FLASH_OK;
}

flash_result_t flash_read_checked(const flash_region_t *region, uintptr_t addr,
		void *dst, size_t bytes)
{
	uint8_t *cursor = dst;
	if (cursor == NULL || !allowed(region, addr, bytes)) {
		return FLASH_INVALID;
	}
	while (bytes > 0) {
		uintptr_t phrase = addr - addr % PHRASE_BYTES;
		size_t offset = addr - phrase;
		size_t count = PHRASE_BYTES - offset;
		flash_blank_t blank;
		flash_result_t result = flash_probe(region, phrase, PHRASE_BYTES, &blank);
		if (result != FLASH_OK) {
			return result;
		}
		if (count > bytes) {
			count = bytes;
		}
		if (blank == FLASH_BLANK) {
			memset(cursor, 0xff, count);
		} else {
			uint8_t data[PHRASE_BYTES];
			FlashDrv_DFlashResult status = FlashDrv_DFlashReadChecked(&cvm_mcu.flashDrv,
					(uint32_t)phrase, data);
			if (status != FLASHDRV_DF_OK) {
				return command_result(status);
			}
			memcpy(cursor, data + offset, count);
		}
		cursor += count;
		addr += count;
		bytes -= count;
	}
	return FLASH_OK;
}

flash_result_t flash_program(const flash_region_t *region, uintptr_t addr,
		const void *src, size_t bytes)
{
	const uint8_t *cursor = src;
	flash_blank_t blank;
	if (cursor == NULL) {
		return FLASH_INVALID;
	}
	flash_result_t result = flash_probe(region, addr, bytes, &blank);
	if (result != FLASH_OK) {
		return result;
	}
	if (blank != FLASH_BLANK) {
		return FLASH_NOT_ERASED;
	}
	while (bytes > 0) {
		FlashDrv_DFlashResult status = FlashDrv_DFlashProgramChecked(&cvm_mcu.flashDrv,
				(uint32_t)addr, cursor);
		if (status != FLASHDRV_DF_OK) {
			return command_result(status);
		}
		addr += PHRASE_BYTES;
		cursor += PHRASE_BYTES;
		bytes -= PHRASE_BYTES;
	}
	return FLASH_OK;
}

flash_result_t flash_erase_sector(const flash_region_t *region, uintptr_t addr)
{
	flash_blank_t blank;
	if (addr % FLASH_PAGE_SZ != 0) {
		return FLASH_INVALID;
	}
	flash_result_t result = flash_probe(region, addr, FLASH_PAGE_SZ, &blank);
	if (result != FLASH_OK || blank == FLASH_BLANK) {
		return result;
	}
	FlashDrv_DFlashResult status = FlashDrv_DFlashSectionChecked(&cvm_mcu.flashDrv,
			FLASHDRV_DF_ERASE_SECTOR, (uint32_t)addr, FLASH_PAGE_SZ);
	if (status != FLASHDRV_DF_OK) {
		return command_result(status);
	}
	result = flash_probe(region, addr, FLASH_PAGE_SZ, &blank);
	if (result == FLASH_OK && blank != FLASH_BLANK) {
		return FLASH_VERIFY;
	}
	return result;
}

bool flash_observe_timeout(flash_timeout_info_t *info)
{
	FlashDrv_DFlashTimeout observation;
	if (info == NULL || !FlashDrv_ObserveDFlashTimeout(&cvm_mcu.flashDrv, &observation)) {
		return false;
	}
	info->address = observation.address;
	info->opcode = observation.opcode;
	info->controller_status = observation.status;
	info->suspended = observation.suspended;
	info->completed_late = observation.complete;
	return true;
}

int flash_is_blank(const void *addr, size_t bytes)
{
	flash_blank_t blank;
	if (flash_probe(&physical_window, (uintptr_t)addr, bytes, &blank) != FLASH_OK) {
		return -1;
	}
	return blank == FLASH_BLANK;
}

int flash_Read(void *dest, const void *src, size_t bytes)
{
	if (flash_read_checked(&physical_window, (uintptr_t)src, dest, bytes) != FLASH_OK) {
		return -1;
	}
	return (int)bytes;
}

int flash_Write(const void *dest, const void *src, size_t bytes)
{
	if (flash_program(&physical_window, (uintptr_t)dest, src, bytes) != FLASH_OK) {
		return -1;
	}
	return (int)bytes;
}

int flash_Erase(const void *dest, size_t pages)
{
	uintptr_t addr = (uintptr_t)dest;
	if (pages == 0 || pages > FLASH_PAGES || addr % FLASH_PAGE_SZ != 0) {
		return -1;
	}
	if (!allowed(&physical_window, addr, pages * FLASH_PAGE_SZ)) {
		return -1;
	}
	while (pages > 0) {
		if (flash_erase_sector(&physical_window, addr) != FLASH_OK) {
			return -1;
		}
		addr += FLASH_PAGE_SZ;
		--pages;
	}
	return 0;
}
