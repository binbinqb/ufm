/* flash.c
 * 	dusk@2010 initial version
 *  miaofng@2021-06-04 port to ll driver
 */

#include "ulp/sys.h"
#include "stm32g0xx.h"
#include "ulp/flash.h"
#include <string.h>
#include "stm32g0xx_ll_utils.h"

int flash_get_size(void)
{
	int kbytes = LL_GetFlashSize();
	return kbytes << 10;
}

int flash_page_get_size(int page)
{
	return 2048;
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

/*flash hal driver uses too many global variable and time dependence,
avoid to full use it*/
int flash_Erase(const void *dest, size_t npages)
{
	int page_dest = flash_get_page((int)dest);
	uint32_t page_err = 0;

	HAL_FLASH_Unlock();
	FLASH_EraseInitTypeDef EraseInitStruct = {0};
#if CONFIG_STM32G030xx == 1
	EraseInitStruct.Banks       = FLASH_BANK_1;
#else
	EraseInitStruct.Banks       = (page_dest < 128) ? FLASH_BANK_1 : FLASH_BANK_2;
#endif
	EraseInitStruct.TypeErase   = FLASH_TYPEERASE_PAGES;
	EraseInitStruct.Page        = page_dest;
	EraseInitStruct.NbPages     = npages;
	sys_assert(HAL_FLASHEx_Erase(&EraseInitStruct, &page_err) == HAL_OK);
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
	int ecode = -1;
	int nwords = (bytes + 7) / 8;
	HAL_FLASH_Unlock();
	for(int i = 0; i < nwords; i ++) {
		uint32_t addr = (int)pdest + (i << 3);
		uint64_t data = *((uint64_t *)psrc + i);
		sys_verify(HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr, data) == HAL_OK);
	}
	ecode = 0;
error:
	HAL_FLASH_Lock();
	return ecode;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
