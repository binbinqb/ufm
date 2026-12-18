/* flash.c
 *
 *  miaofng@2020-07-14 port to stm32f4
 *  miaofng@2020-10-07 port to stm32l431
 *  miaofng@2021-04-02 port to hc32l13x
 *
 *  miaofng@2021-06-11 port to stm8l15x
 *  - algo is based on data eeprom not flash
 *  - emulated 1 page = 4bytes to avoid block access(code should run in ram)
 */

#include "ulp/sys.h"
#include "ulp/flash.h"
#include <string.h>

int flash_page_get_size(int page)
{
	return 4;
}

int flash_get_size(void)
{
	/*
	STM8L052C 256
	STM8L152C 1KB
	*/
	return 256;
}

int flash_get_addr(int page)
{
	int addr = FLASH_DATA_EEPROM_START_PHYSICAL_ADDRESS;
	addr += page << 2;
	return addr;
}

int flash_get_page(int addr)
{
	addr -= (addr >= FLASH_DATA_EEPROM_START_PHYSICAL_ADDRESS) ? FLASH_DATA_EEPROM_START_PHYSICAL_ADDRESS : 0;
	return addr >> 2;
}

int flash_Erase(const void *pdest, size_t npages)
{
	FLASH_Unlock(FLASH_MemType_Data);
	while(!FLASH_GetFlagStatus(FLASH_FLAG_DUL));

	asm("sim"); //must add!!!lost my half day to solve this problem
	int32_t dst = (uint32_t) pdest;
	int bytes = npages << 2;
	for(int i = 0; i < bytes; i ++) {
		FLASH_EraseByte(dst + i);
		while(!FLASH_GetFlagStatus(FLASH_FLAG_EOP));
	}
	asm("rim");

	FLASH_Lock(FLASH_MemType_Data);
	return 0;
}

int flash_Write(const void *pdest, const void *psrc, size_t bytes)
{
	/* Define flash programming Time*/
	FLASH_SetProgrammingTime(FLASH_ProgramTime_Standard);

	FLASH_Unlock(FLASH_MemType_Data);
	while(!FLASH_GetFlagStatus(FLASH_FLAG_DUL));

	asm("sim"); //must add!!!lost my half day to solve this problem
	int32_t dst = (uint32_t) pdest;
	const uint32_t *src = psrc;
	int words = bytes >> 2;
	for(int i = 0; i < words; i ++) {
		FLASH_ProgramWord(dst + (i << 2), src[i]);
		while(!FLASH_GetFlagStatus(FLASH_FLAG_EOP));
		//while(!FLASH_GetFlagStatus(FLASH_FLAG_HVOFF));
	}
	asm("rim");

	FLASH_Lock(FLASH_MemType_Data);
	return 0;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
