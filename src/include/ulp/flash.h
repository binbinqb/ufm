/**
 * @file    flash.h
 * @brief   Physical flash geometry and legacy byte/page access.
 * @details CVM0146 also exposes checked operations on an explicit product region.
 * @author  binbina <qingbinjia@qq.com> (CVM0146 checked extension)
 */
/* flash.h
 * 	dusk@2010 initial version
 *	miaofng@2010, revise this file to a common flash api header<device independent>
 */
#ifndef __FLASH_H_
#define __FLASH_H_

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <ulp/sys.h>

#define FLASH_PAGE_NR FLASH_PAGES

#if CONFIG_CPU_CVM0146 == 1
	/* Common DFlash window, independent of the EEPROM partition. */
	#define CVM_DFLASH_BASE		0x10000000U
	#define FLASH_PAGE_SZ		1024
	#define FLASH_BYTES		(128 * 1024)
	#define FLASH_PAGES		(FLASH_BYTES / FLASH_PAGE_SZ)
	#define FLASH_ADDR(page)	flash_get_addr(page)
	/** @brief Explicit half-open, sector-aligned DFlash region owned by the caller. */
	typedef struct {
		uintptr_t start;
		size_t bytes;
	} flash_region_t;

	/** @brief Result of one synchronous foreground request. No implicit retry. */
	typedef enum {
		FLASH_OK, FLASH_INVALID, FLASH_BUSY, FLASH_ACCESS, FLASH_PROTECTED,
		FLASH_ECC_CORRECTED, FLASH_ECC_UNCORRECTABLE,
		FLASH_PRIOR_ECC_CORRECTED, FLASH_PRIOR_ECC_UNCORRECTABLE,
		FLASH_IO, FLASH_VERIFY, FLASH_NOT_ERASED,
		FLASH_OUTCOME_UNKNOWN, FLASH_QUARANTINED
	} flash_result_t;

	/** @brief Confirmed physical observation; neither value implies a logical record. */
	typedef enum { FLASH_BLANK, FLASH_NONBLANK } flash_blank_t;

	/**
	 * @brief Probe every required sector segment; do not infer health from an early mismatch.
	 * @param[in] region Allowed physical interval.
	 * @param[in] addr Phrase-aligned address.
	 * @param[in] bytes Positive multiple of 8.
	 * @param[out] blank Written only after every segment has a definite result.
	 * @return FLASH_OK or the first failed step.
	 */
	flash_result_t flash_probe(const flash_region_t *region, uintptr_t addr,
			size_t bytes, flash_blank_t *blank);

	/**
	 * @brief Read an arbitrary byte span, including a proven erased phrase as FF.
	 * @param[in] region Allowed physical interval.
	 * @param[in] addr First byte.
	 * @param[out] dst Buffer for bytes; its entire contents are invalid on failure.
	 * @param[in] bytes Positive byte count.
	 * @return FLASH_OK only for a complete read.
	 */
	flash_result_t flash_read_checked(const flash_region_t *region, uintptr_t addr,
			void *dst, size_t bytes);

	/**
	 * @brief Program previously erased phrases and check every phrase against src.
	 * @param[in] region Allowed physical interval.
	 * @param[in] addr Phrase-aligned address.
	 * @param[in] src Stable bytes.
	 * @param[in] bytes Positive multiple of 8.
	 * @return Failure can leave a programmed prefix. Unknown means a command was launched.
	 */
	flash_result_t flash_program(const flash_region_t *region, uintptr_t addr,
			const void *src, size_t bytes);

	/**
	 * @brief Erase one authorized sector and probe it again, or skip a proven blank sector.
	 * @param[in] region Allowed physical interval.
	 * @param[in] addr Aligned sector start.
	 * @return FLASH_OK only for a confirmed blank sector.
	 */
	flash_result_t flash_erase_sector(const flash_region_t *region, uintptr_t addr);

	/** @brief Passive observation, not a completion event or a right to retry. */
	typedef struct {
		uint32_t address;           /**< First timed-out command's address. */
		uint32_t controller_status; /**< Raw status sampled at observation time. */
		uint8_t opcode;             /**< FTFC command associated with the timeout. */
		bool suspended;             /**< Erase is suspended; CCIF does not mean done. */
		bool completed_late;        /**< Hardware is idle now; the original outcome remains unknown. */
	} flash_timeout_info_t;

	/**
	 * @brief Observe a quarantined operation without issuing any Flash command.
	 * @param[out] info First timeout identity and current status; unchanged if false.
	 * @return True while isolated, including after a late terminal observation.
	 */
	bool flash_observe_timeout(flash_timeout_info_t *info);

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
