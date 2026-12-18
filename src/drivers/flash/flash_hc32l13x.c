/* flash.c
 *
 *  miaofng@2020-07-14 port to stm32f4
 *  miaofng@2020-10-07 port to stm32l431
 *  miaofng@2021-04-02 port to hc32l13x
 *
 */

#include "ulp/sys.h"
#include "ulp/flash.h"
#include <string.h>
#include "sysctrl.h"
#include "flash.h"
#include "system_hc32l13x.h"

#define FLASH_BASE 0

int flash_get_size(void)
{
	int bytes = *(unsigned *)0x00100C70;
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
	int hclk = Sysctrl_GetHClkFreq();
	if(Flash_Init(hclk / 4000000, TRUE) == 0) { //48MHZ->12
		page_dest = flash_get_page((int)dest);
		for(int i = 0; i < npages; i ++) {
			int addr = flash_get_addr(page_dest + i);
			if(Flash_SectorErase(addr)) {
				page_dest = -1;
				break;
			}
		}
	}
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
	int nwords = (bytes + 3) / 4;
	int dest = (int) pdest;
	uint32_t word;

	for(int i = 0; i < nwords; i ++) {
		memcpy(&word, &src[i * 4], 4);
		if(Flash_WriteWord(dest + i * 4, word) != 0) {
			ecode = 1;
			break;
		}
	}

	return ecode;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
