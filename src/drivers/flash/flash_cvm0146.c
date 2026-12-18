#include "ulp/flash.h"
#include <string.h>

#define PHRASE FLASHDRV_PHRASE_SIZE
#define DFLASH_END (CVM_DFLASH_BASE + FLASH_BYTES)

#if FLASH_PAGE_SZ != FLASHDRV_DFLASH_SECTOR_SIZE || FLASH_BYTES != FEATURE_DFLASH_SIZE
#error Check CVM0146 DFlash geometry
#endif

int flash_page_get_size(int page)
{
	return (unsigned)page < FLASH_PAGES ? FLASH_PAGE_SZ : 0;
}

int flash_get_size(void)
{
	return FLASH_BYTES;
}

int flash_get_page(int addr)
{
	unsigned offset = (unsigned)addr - CVM_DFLASH_BASE;
	return offset < FLASH_BYTES ? (int)(offset / FLASH_PAGE_SZ) : -1;
}

int flash_get_addr(int page)
{
	return flash_page_get_size(page) ? (int)(CVM_DFLASH_BASE + page * FLASH_PAGE_SZ) : -1;
}

static int valid_range(uintptr_t addr, size_t n)
{
	return addr >= CVM_DFLASH_BASE && addr < DFLASH_END && n && n <= DFLASH_END - addr;
}

/* Read1sSection cannot cross a physical sector boundary. */
int flash_is_blank(const void *addr, size_t n)
{
	uintptr_t a = (uintptr_t)addr;
	if (!valid_range(a, n) || a % PHRASE || n % PHRASE)
		return -1;
	while (n) {
		size_t count = FLASH_PAGE_SZ - a % FLASH_PAGE_SZ;
		if (count > n)
			count = n;
		FlashDrv_Status rc = FlashDrv_Read1sSection(&cvm_mcu.flashDrv, (uint32_t *)a, count);
		if (rc != FLASHDRV_STATUS_SUCCESS)
			return rc == FLASHDRV_STATUS_ERROR ? 0 : -1;
		a += count;
		n -= count;
	}
	return 1;
}

int flash_Erase(const void *dest, size_t pages)
{
	uintptr_t a = (uintptr_t)dest;
	if (a % FLASH_PAGE_SZ || pages > FLASH_PAGES || !valid_range(a, pages * FLASH_PAGE_SZ))
		return -1;
	for (; pages; --pages, a += FLASH_PAGE_SZ) {
		int blank = flash_is_blank((void *)a, FLASH_PAGE_SZ);
		if (blank < 0)
			return -1;
		if (!blank && (FlashDrv_EraseSector(&cvm_mcu.flashDrv, (uint32_t *)a,
				FLASHDRV_SCTERS_RETRY) != FLASHDRV_STATUS_SUCCESS ||
				flash_is_blank((void *)a, FLASH_PAGE_SZ) != 1))
			return -1;
	}
	return 0;
}

int flash_Write(const void *dest, const void *src, size_t bytes)
{
	if (!src || flash_is_blank(dest, bytes) != 1)
		return -1;
	for (size_t i = 0; i < bytes; i += PHRASE) {
		uint32_t *addr = (uint32_t *)((uintptr_t)dest + i);
		uint32_t data[PHRASE / sizeof(uint32_t)];
		memcpy(data, (const uint8_t *)src + i, PHRASE);
		if (FlashDrv_ProgramPhrase(&cvm_mcu.flashDrv, addr, (uint8_t *)data, true)
				!= FLASHDRV_STATUS_SUCCESS ||
		    FlashDrv_CheckPhrase(&cvm_mcu.flashDrv, addr, (uint8_t *)data)
				!= FLASHDRV_STATUS_SUCCESS)
			return -1;
	}
	return bytes;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	uintptr_t a = (uintptr_t)src;
	if (!dest || !valid_range(a, n))
		return -1;
	size_t remaining = n;
	while (remaining) {
		uintptr_t p = a - a % PHRASE;
		size_t offset = a - p;
		size_t count = PHRASE - offset;
		if (count > remaining)
			count = remaining;
		int blank = flash_is_blank((void *)p, PHRASE);
		if (blank < 0)
			return -1;
		if (blank) {
			memset(dest, 0xff, count);
		} else {
			uint32_t data[PHRASE / sizeof(uint32_t)];
			if (FlashDrv_CheckEccState(&cvm_mcu.flashDrv, (uint32_t *)p) != FLASHDRV_STATUS_SUCCESS)
				return -1;
			memcpy(data, (void *)p, PHRASE);
			if (FlashDrv_CheckPhrase(&cvm_mcu.flashDrv, (uint32_t *)p, (uint8_t *)data)
					!= FLASHDRV_STATUS_SUCCESS)
				return -1;
			memcpy(dest, (uint8_t *)data + offset, count);
		}
		dest = (uint8_t *)dest + count;
		a += count;
		remaining -= count;
	}
	return n;
}
