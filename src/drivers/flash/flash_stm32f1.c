/* flash.c
 * 	dusk@2010 initial version
 *  miaofng@2021-06-04 port to ll driver
 */

#include "ulp/sys.h"
#include "stm32f1xx.h"
#include "ulp/flash.h"
#include <string.h>
#include "stm32f1xx_hal_flash.h"

int flash_get_size(void)
{
	int kbytes = *(uint16_t *)0x1ffff7e0;
	return kbytes << 10;
}

int flash_page_get_size(int page)
{
	int flash_size = flash_get_size();
	int page_size = 1024; //low-density or medium-density
	page_size = (flash_size > 128*1024) ? 2048 : page_size; //high-density or connectivity line
	return page_size;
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

static int wait_for_last_operation(int bank, int ms)
{
	int ecode = -1;
	time_t deadline = time_get(ms);
	while(1) {
		sys_verify(time_left(deadline) > 0);
		int flag_to_wait = FLASH_FLAG_BSY;
		#if defined(FLASH_BANK2_END)
		flag_to_wait = (bank == 1) ? FLASH_FLAG_BSY_BANK2 : flag_to_wait;
		#endif /* FLASH_BANK2_END */
		if(__HAL_FLASH_GET_FLAG(flag_to_wait)) {}
		else break;
	}

	//check flags
	if(bank == 0) {
		if (__HAL_FLASH_GET_FLAG(FLASH_FLAG_EOP)) {
			__HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP);
		}

		sys_verify(__HAL_FLASH_GET_FLAG(FLASH_FLAG_WRPERR) == 0);
		sys_verify(__HAL_FLASH_GET_FLAG(FLASH_FLAG_OPTVERR) == 0);
		sys_verify(__HAL_FLASH_GET_FLAG(FLASH_FLAG_PGERR) == 0);
	}
#if defined(FLASH_BANK2_END)
	else {
		if (__HAL_FLASH_GET_FLAG(FLASH_FLAG_EOP_BANK2)) {
			__HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP_BANK2);
		}

		sys_verify(__HAL_FLASH_GET_FLAG(FLASH_FLAG_WRPERR_BANK2) == 0);
		sys_verify(__HAL_FLASH_GET_FLAG(FLASH_FLAG_OPTVERR_BANK2) == 0);
		sys_verify(__HAL_FLASH_GET_FLAG(FLASH_FLAG_PGERR_BANK2) == 0);
	}
#endif /* FLASH_BANK2_END */

	ecode = 0;
error:
	return ecode;
}

/*flash hal driver uses too many global variable and time dependence,
avoid to full use it*/
int flash_Erase(const void *dest, size_t npages)
{
	int page_dest = flash_get_page((int)dest);
	HAL_FLASH_Unlock();
	for(int i = 0; i < npages; i ++) {
		int addr = flash_get_addr(page_dest + i);
		#if defined(FLASH_BANK2_END)
		if(PageAddress > FLASH_BANK1_END) {
			SET_BIT(FLASH->CR2, FLASH_CR2_PER);
			WRITE_REG(FLASH->AR2, addr);
			SET_BIT(FLASH->CR2, FLASH_CR2_STRT);
			sys_assert(wait_for_last_operation(1, 100) == 0);
			CLEAR_BIT(FLASH->CR2, FLASH_CR2_PER);
		} else
		#endif /* FLASH_BANK2_END */
		{
			/* Proceed to erase the page */
			SET_BIT(FLASH->CR, FLASH_CR_PER);
			WRITE_REG(FLASH->AR, addr);
			SET_BIT(FLASH->CR, FLASH_CR_STRT);
			sys_assert(wait_for_last_operation(0, 100) == 0);
			CLEAR_BIT(FLASH->CR, FLASH_CR_PER);
		}
	}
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
	int nwords = (bytes + 1) / 2;
	int dest = (int) pdest;
	uint16_t word;

	HAL_FLASH_Unlock();
	for(int i = 0; i < nwords; i ++, dest += sizeof(word)) {
		memcpy(&word, &src[i << 1], sizeof(word));
#if defined(FLASH_BANK2_END)
		if(dest > FLASH_BANK1_END) {
			/* Proceed to program the new data */
			SET_BIT(FLASH->CR2, FLASH_CR2_PG);
			*(uint16_t *) dest = word;
			sys_assert(wait_for_last_operation(1, 100) == 0);
		} else
#endif /* FLASH_BANK2_END */
		{
			/* Proceed to program the new data */
			SET_BIT(FLASH->CR, FLASH_CR_PG);
			*(uint16_t *) dest = word;
			sys_assert(wait_for_last_operation(0, 100) == 0);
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
