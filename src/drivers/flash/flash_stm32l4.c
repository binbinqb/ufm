/* flash.c
 *
 *  miaofng@2020-07-14 port to stm32f4
 *  miaofng@2020-10-07 port to stm32l431
 *
 */

#include "ulp/sys.h"
#include "stm32l4xx_hal_flash.h"
#include "ulp/flash.h"
#include <string.h>

int flash_get_size(void)
{
	return FLASH_SIZE;
}

int flash_page_get_size(int page)
{
	return FLASH_PAGE_SIZE;
}

int flash_get_addr(int page)
{
	int addr = FLASH_BASE;
	for(int i = 0; i < page; i ++) {
		addr += flash_page_get_size(i);
	}
	return addr;
}

int flash_get_page(int addr)
{
	int page, addr_of_next_page;
	addr += (addr < FLASH_BASE) ? FLASH_BASE : 0;
	for(page = 0;; page ++) {
		addr_of_next_page = flash_get_addr(page + 1);
		if(addr_of_next_page > addr) break;
	}
	return page;
}

int flash_Erase(const void *dest, size_t npages)
{
	int page_dest = flash_get_page((int)dest);

	uint32_t PAGEError = 0;
	FLASH_EraseInitTypeDef EraseInitStruct;
	EraseInitStruct.TypeErase   = FLASH_TYPEERASE_PAGES;
	EraseInitStruct.Banks       = FLASH_BANK_1;
	EraseInitStruct.Page        = page_dest;
	EraseInitStruct.NbPages     = npages;

	HAL_FLASH_Unlock();
	__HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_OPTVERR);
	HAL_FLASHEx_Erase(&EraseInitStruct, &PAGEError);
	HAL_FLASH_Lock();
	return page_dest;
}

/*
    00 01 02 03
00: AA BB CC DD
01: XX AA BB CC
02: XX XX AA BB
03: XX XX XX AA
*/
int flash_Write(const void *pdest, const void *psrc, size_t bytes)
{
	int ecode = 0;
	const char *src = (const char *) psrc;
	int ndwords = (bytes + 7) / 8;
	int dest = (int) pdest;
	uint64_t word;

	HAL_FLASH_Unlock();
	__HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_OPTVERR);

	for(int i = 0; i < ndwords; i ++) {
		memcpy(&word, &src[i * 8], 8);
		if(HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, dest + i * 8, word) != HAL_OK) {
			ecode = 1;
			break;
		}
	}

	HAL_FLASH_Lock();
	return ecode;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
