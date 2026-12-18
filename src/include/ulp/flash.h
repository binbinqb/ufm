/* flash.h
 * 	dusk@2010 initial version
 *	miaofng@2010, revise this file to a common flash api header<device independent>
 */
#ifndef __FLASH_H_
#define __FLASH_H_

#include <stddef.h>
#include <ulp/sys.h>

#define FLASH_PAGE_NR FLASH_PAGES

#if CONFIG_CPU_CVM0146 == 1
	/* Common DFlash window, independent of the EEPROM partition. */
	#define CVM_DFLASH_BASE		0x10000000U
	#define FLASH_PAGE_SZ		1024
	#define FLASH_BYTES		(128 * 1024)
	#define FLASH_PAGES		(FLASH_BYTES / FLASH_PAGE_SZ)
	#define FLASH_ADDR(page)	flash_get_addr(page)
	/* Writes require whole, erased 8-byte phrases. */
	int flash_is_blank(const void *addr, size_t bytes);
#elif CONFIG_CPU_STM32F10X == 1
	#define FLASH_PAGE_SZ		flash_page_get_size(0)
	#define FLASH_BYTES			flash_get_size()
	#define FLASH_PAGES			flash_get_page(FLASH_BYTES)
	#define FLASH_ADDR(page)	flash_get_addr(page)
#elif CONFIG_CPU_STM32G0XX == 1
	#define FLASH_PAGE_SZ		flash_page_get_size(0)
	#define FLASH_BYTES			flash_get_size()
	#define FLASH_PAGES			flash_get_page(FLASH_BYTES)
	#define FLASH_ADDR(page)	flash_get_addr(page)
#elif CONFIG_CPU_ADUC706X
	/*ADUC7061 FLASH 16K X 16bit*/
	#define FLASH_PAGE_SZ		512
	#define FLASH_PAGES			(64 - 4) /*upper 2k is reserved for aduc 'kernel'*/
	#define FLASH_ADDR(page)	(0x00080000 + (page) * 512)
#elif CONFIG_CPU_STM32F4 == 1
	#define FLASH_PAGE_SZ		16384
	#define FLASH_BYTES			flash_get_size()
	#define FLASH_PAGES			flash_get_page(FLASH_BYTES)
	#define FLASH_ADDR(page)	flash_get_addr(page)
#else
	#define FLASH_PAGE_SZ		flash_page_get_size(0)
	#define FLASH_BYTES			flash_get_size()
	#define FLASH_PAGES			flash_get_page(FLASH_BYTES)
	#define FLASH_ADDR(page)	flash_get_addr(page)
#endif

int flash_page_get_size(int page);
int flash_get_size(void);
int flash_get_page(int addr);
int flash_get_addr(int page);

//erase pages of flash sectors, which is given by address of dest(must be PAGE_SIZE aligned)
int flash_Erase(const void *dest, size_t pages);

/*write/read flash, return bytes have been wrote/read
note: flash mem space must be erased before program!!!
*/
int flash_Write(const void *dest, const void *src, size_t bytes);
int flash_Read(void *dest, const void *src, size_t n);

#endif /*__FLASH_H_*/
