/* flash.c
 *
 *  miaofng@2020-07-14 port to stm32f4
 *  miaofng@2020-10-07 port to stm32l431
 *  miaofng@2021-04-02 port to hc32l13x
 *  miaofng@2022-03-13 port to hc32f460
 *
 */

#include "ulp/sys.h"
#include "ulp/flash.h"
#include <string.h>
#include "hc32_ddl.h"

#define FLASH_BASE 0

int flash_get_size(void)
{
	int bytes = 32*8192;
#if CONFIG_HC32F460XE == 1
	bytes = 64*8192;
#endif
	return bytes;
}

int flash_page_get_size(int page)
{
	return 8192;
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
	int page_dest = -1;
	EFM_Unlock();
	EFM_FlashCmd(Enable);
	while(Set != EFM_GetFlagStatus(EFM_FLAG_RDY));
	page_dest = flash_get_page((int)dest);
	for(int i = 0; i < npages; i ++) {
		int addr = flash_get_addr(page_dest + i);
		if(EFM_SectorErase(addr)) {
			page_dest = -1;
			break;
		}
	}

	EFM_Lock();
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
	EFM_Unlock();
	EFM_FlashCmd(Enable);
	while(Set != EFM_GetFlagStatus(EFM_FLAG_RDY));
#if 0
	//must run in RAM
	EFM_SequenceProgram((uint32_t)pdest, (uint32_t) bytes, (void *)psrc);
#else
	{
		uint32_t dst = (uint32_t) pdest;
		uint32_t *src = (uint32_t *) psrc; 
		int nwords = (bytes + 3) >> 2;
		for(int i = 0; i < nwords; i ++) {
			EFM_SingleProgram(dst, src[i]);
			dst += 4;
		}
	}
#endif
	EFM_Lock();
	return 0;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
