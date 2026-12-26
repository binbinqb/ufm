/**
 * @file    flash.h
 * @brief   CVM0146 DFlash 分区访问。仅在前台调用，分区权限由产品定义。
 * @author  binbina <qingbinjia@qq.com>
 */
#ifndef UFM_FLASH_H
#define UFM_FLASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 物理窗口仅用于校验地址。产品必须传入自己实际使用的分区。 */
#define CVM_DFLASH_BASE 0x10000000U
#define FLASH_PAGE_SZ   1024U
#define FLASH_BYTES     (128U * 1024U)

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

#endif
