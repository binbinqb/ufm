/* flash.c
 *
 * 	dusk@2010 initial version
 *  miaofng@2020-07-14	port to stm32f4
 *
 */

#include "ulp/sys.h"
#include "stm32f4xx.h"
#include "flash.h"
#include <string.h>

/*STM32 flash start address*/
#define PAGE_SIZE (FLASH_PAGE_SZ)
#define PAGE_MASK (PAGE_SIZE - 1)

int flash_get_size(void)
{
	/*chip size(unit: KB) = 0x1FFF7A20 high 16bit*/
	int kbytes = * (unsigned short *)0x1FFF7A22;
	return kbytes << 10;
}

int flash_page_get_size(int page)
{
	/*
	bank1 sector 00..03	=> 016KB(064KB*1 in total)
	bank1 sector 04		=> 064KB(064KB*1 in total)
	bank1 sector 05-11	=> 128KB(128KB*7 in total)
	bank2 sector 12-15	=> 016KB(064KB*1 in total)
	bank2 sector 16		=> 064KB(064KB*1 in total)
	bank2 sector 17-23	=> 128KB(128KB*7 in total)
	*/

	int page_size = 0;
	switch(page) {
	case 0:
	case 1:
	case 2:
	case 3:
		page_size = 1 << 14;
		break;
	case 4:
		page_size = 1 << 16;
		break;
	default:
		page_size = 1 << 17;
	}

	return page_size;
}

int flash_get_addr(int page)
{
	int addr = 0x08000000;
	for(int i = 0; i < page; i ++) {
		addr += flash_page_get_size(i);
	}
	return addr;
}

int flash_get_page(int addr)
{
	int page, addr_of_next_page;
	addr += (addr < 0x08000000) ? 0x08000000 : 0;
	for(page = 0;; page ++) {
		addr_of_next_page = flash_get_addr(page + 1);
		if(addr_of_next_page > addr) break;
	}
	return page;
}

int flash_Erase(const void *dest, size_t npages)
{
	const int stm32f4_sector_list[] = {
		FLASH_Sector_0 , /*0x00*/
		FLASH_Sector_1 , /*0x08*/
		FLASH_Sector_2 ,
		FLASH_Sector_3 ,
		FLASH_Sector_4 ,
		FLASH_Sector_5 ,
		FLASH_Sector_6 ,
		FLASH_Sector_7 ,
		FLASH_Sector_8 ,
		FLASH_Sector_9 ,
		FLASH_Sector_10, /*0x50*/
		FLASH_Sector_11, /*0x58*/
	};

	int page_dest = flash_get_page((int)dest);

	FLASH_Unlock();
	FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |
		FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR|FLASH_FLAG_PGSERR);

	for(int i = 0; i < npages; i ++) {
		int page = page_dest + i;
		sys_assert(page < sizeof(stm32f4_sector_list) / sizeof(stm32f4_sector_list[0]));
		if(FLASH_EraseSector(stm32f4_sector_list[page], VoltageRange_3) != FLASH_COMPLETE)
			break;
	}

	FLASH_Lock();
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
	int word = 0;

	FLASH_Unlock();
	FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |
		FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR|FLASH_FLAG_PGSERR);

	for(int i = 0; i < nwords; i ++) {
		memcpy(&word, &src[i * 4], 4);
		if(FLASH_ProgramWord(dest + i * 4, word) != FLASH_COMPLETE) {
			ecode = 1;
			break;
		}
	}

	FLASH_Lock();
	return ecode;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
