/* flash.c
 *
 *  miaofng@2020-07-14 port to stm32f4
 *  miaofng@2020-10-07 port to stm32l431
 *  miaofng@2021-04-02 port to hc32l13x
 *  miaofng@2022-03-13 port to hc32f460
 *  miaofng@2022-05-26 port to ch579
 *
 */

#include "ulp/sys.h"
#include "ulp/flash.h"
#include <string.h>
#include "intrinsics.h"

#define FLASH_BASE DATA_FLASH_ADDR

int flash_get_size(void)
{
	return 2048;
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
	for(int i = 0; i < npages; i ++) {
		int addr = flash_get_addr(page_dest + i);
		if(FlashBlockErase(addr)) {
			page_dest = -1;
			break;
		}
	}

	return page_dest;
}

int flash_Write(const void *pdest, const void *psrc, size_t bytes)
{
	uint8_t ecode = FlashWriteBuf((uint32_t) pdest, (uint32_t) psrc, bytes);
	return ecode;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
