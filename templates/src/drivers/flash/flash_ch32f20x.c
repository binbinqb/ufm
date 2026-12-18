/* flash.c
 *
 *  miaofng@2020-07-14 port to stm32f4
 *  miaofng@2020-10-07 port to stm32l431
 *  miaofng@2021-04-02 port to hc32l13x
 *  miaofng@2022-03-13 port to hc32f460
 *  miaofng@2022-05-26 port to ch579
 *  miaofng@2022-06-20 port to ch32f207
 *
 */

#include "ulp/sys.h"
#include "ulp/flash.h"
#include <string.h>
#include "intrinsics.h"
#include "ch32f20x.h"
#include "ch32f20x_flash.h"

#ifndef FLASH_BASE
#define FLASH_BASE 0
#endif

int flash_get_size(void)
{
	int bytes = 0;
#if CONFIG_CPU_CH32F203x6 == 1
	bytes = 32*1024;
#endif
#if CONFIG_CPU_CH32F203x8 == 1
	bytes = 64*1024;
#endif
#if CONFIG_CPU_CH32F203xB == 1
	bytes = 128*1024;
#endif
#if CONFIG_CPU_CH32F203xC == 1
	bytes = 256*1024;
#endif
#if CONFIG_CPU_CH32F207 == 1
	bytes = 256*1024;
#endif
#if CONFIG_CPU_CH32F208 == 1
	bytes = 128*1024;
#endif
	return bytes;
}

int flash_page_get_size(int page)
{
	return 256;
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

	RCC->CFGR0 |= (uint32_t)RCC_HPRE_DIV2; //???
	__disable_irq();
#if 0
	FLASH_Unlock();
	FLASH_ClearFlag(
		FLASH_FLAG_BSY | FLASH_FLAG_EOP | \
		FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR \
	);

	for(int i = 0; i < npages; i ++) {
		int addr = flash_get_addr(page_dest + i);
		FLASH_Status status = FLASH_ErasePage(addr);
		if(status != FLASH_COMPLETE) {
			page_dest = -1;
			break;
		}
	}

	FLASH_Lock();
#else
	FLASH_Unlock_Fast();
	for(int i = 0; i < npages; i ++) {
		int addr = flash_get_addr(page_dest + i);
		FLASH_ErasePage_Fast(addr);
	}
	FLASH_Lock_Fast();
#endif
	RCC->CFGR0 &= ~(uint32_t)RCC_HPRE_DIV2;
	__enable_irq();
	return page_dest;
}

static int FlashWriteBuf( uint32_t addr, uint32_t *pbuf, int bytes)
{
	int ecode = -1;
	int nwords = bytes >> 2;
	for(int i = 0; i < nwords; i ++) {
		FLASH_Status status = FLASH_ProgramWord(
			addr + (i << 2),
			pbuf[i]
		);

		sys_verify(status == FLASH_COMPLETE);
	}

	ecode = 0;
error:
	return ecode;
}

#if 1
/* Flash Control Register bits */
#define CR_PG_Set                ((uint32_t)0x00000001)
#define CR_PG_Reset              ((uint32_t)0xFFFFFFFE)
#define CR_PER_Set               ((uint32_t)0x00000002)
#define CR_PER_Reset             ((uint32_t)0xFFFFFFFD)
#define CR_MER_Set               ((uint32_t)0x00000004)
#define CR_MER_Reset             ((uint32_t)0xFFFFFFFB)
#define CR_OPTPG_Set             ((uint32_t)0x00000010)
#define CR_OPTPG_Reset           ((uint32_t)0xFFFFFFEF)
#define CR_OPTER_Set             ((uint32_t)0x00000020)
#define CR_OPTER_Reset           ((uint32_t)0xFFFFFFDF)
#define CR_STRT_Set              ((uint32_t)0x00000040)
#define CR_LOCK_Set              ((uint32_t)0x00000080)
#define CR_FAST_LOCK_Set         ((uint32_t)0x00008000)
#define CR_PAGE_PG 	             ((uint32_t)0x00010000)
#define CR_PAGE_ER				       ((uint32_t)0x00020000)
#define CR_BER32 	               ((uint32_t)0x00040000)
#define CR_BER64 			           ((uint32_t)0x00080000)
#define CR_PG_STRT               ((uint32_t)0x00200000)

/* FLASH Status Register bits */
#define SR_BSY 					         ((uint32_t)0x00000001)
#define SR_WR_BSY 			         ((uint32_t)0x00000002)
#define SR_WRPRTERR 		         ((uint32_t)0x00000010)
#define SR_EOP 					         ((uint32_t)0x00000020)

void flash_program_fast( uint32_t Page_Address, uint32_t *pbuf, int bytes)
{
	uint8_t size = bytes >> 2;

	//Page_Address &= 0xFFFFFF00;

	FLASH->CTLR |= CR_PAGE_PG;
	while( FLASH->STATR & SR_BSY );
	while( FLASH->STATR & SR_WR_BSY );

	while(size) {
		*( uint32_t * )Page_Address = *( uint32_t * )pbuf;
		Page_Address += 4;
		pbuf += 1;
		size -= 1;
		while( FLASH->STATR & SR_WR_BSY );
	}

	FLASH->CTLR |= CR_PG_STRT;
	while( FLASH->STATR & SR_BSY );
	FLASH->CTLR &= ~CR_PAGE_PG;
}
#endif

int flash_Write(const void *pdest, const void *psrc, size_t bytes)
{
	int ecode = -1;
	int page_dest = flash_get_page((int) pdest);

	RCC->CFGR0 |= (uint32_t)RCC_HPRE_DIV2;
	__disable_irq();
#if 0
	FLASH_Unlock();
	ecode = FlashWriteBuf((uint32_t) pdest, (uint32_t) psrc, bytes);
	FLASH_Lock();
#else
	FLASH_Unlock_Fast();
	{
		int i = 0;
		int left = bytes;
		while(left > 0) {
			int addr = flash_get_addr(page_dest);
			int page_ofst = (int) pdest - addr;
			int page_size = flash_page_get_size(page_dest);
			int page_left = page_size - page_ofst;

			int bytes_to_prog = left > page_left ? page_left : left;
			flash_program_fast(addr + page_ofst, (uint8_t *) psrc + i, bytes_to_prog);

			page_dest ++;
			i += bytes_to_prog;
			left -= bytes_to_prog;
		}
	}
	FLASH_Lock_Fast();
#endif
	RCC->CFGR0 &= ~(uint32_t)RCC_HPRE_DIV2;
	__enable_irq();
	return ecode;
}

int flash_Read(void *dest, const void *src, size_t n)
{
	memcpy(dest, src, n);
	return n;
}
