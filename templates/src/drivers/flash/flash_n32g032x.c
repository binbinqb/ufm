/* flash.c
 *
 *  miaofng@2020-07-14 port to stm32f4
 *  miaofng@2020-10-07 port to stm32l431
 *  miaofng@2021-04-02 port to hc32l13x
 *  miaofng@2022-03-13 port to hc32f460
 *  miaofng@2022-05-26 port to ch579
 *  miaofng@2022-06-20 port to ch32f207
 *  miaofng@2023-10-21 port to n32g032x
 *
 */

#include "ulp/sys.h"
#include "ulp/flash.h"
#include <string.h>

#ifndef FLASH_BASE
#define FLASH_BASE 0
#endif

int flash_get_size(void)
{
	int bytes = sys_mem_detect_size(FLASH_BASE, 1024);
	return bytes;
}

int flash_page_get_size(int page)
{
	return 512;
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
	page_dest = flash_get_page((int)dest);
	__disable_irq();
	FLASH_Unlock();
	for(int i = 0; i < npages; i ++) {
		int addr = flash_get_addr(page_dest + i);
		FLASH_STS status = FLASH_EraseOnePage(addr);
		if(status != FLASH_COMPL) {
			page_dest = -1;
			break;
		}
	}

	FLASH_Lock();
	__enable_irq();
	return page_dest;
}

static int FlashWriteBuf( uint32_t addr, uint32_t *pbuf, int bytes)
{
	int ecode = -1;
	int nwords = bytes >> 2;
	for(int i = 0; i < nwords; i ++) {
		FLASH_STS status = FLASH_ProgramWord(
			addr + (i << 2),
			pbuf[i]
		);

		sys_verify(status == FLASH_COMPL);
	}

	ecode = 0;
error:
	return ecode;
}

int flash_Write(const void *pdest, const void *psrc, size_t bytes)
{
	int ecode = -1;
	int page_dest = flash_get_page((int) pdest);
	__disable_irq();
	FLASH_Unlock();
	ecode = FlashWriteBuf((uint32_t) pdest, (uint32_t *) psrc, bytes);
	FLASH_Lock();
	__enable_irq();
	return ecode;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
