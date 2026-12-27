/**
 * @file nvm_fee_v1.c
 * @brief 将 NVM 请求交给 V1，限定在 DFlash 第 64、65 页。
 * @details 只有物理判空成功才允许写入。读到全 FF 不能证明介质空白。
 */
#include "ulp/sys.h"
#include "ulp/flash.h"
#include "nvm_backend.h"
#include "fee/fee.h"

/* Reserve DFlash pages 64 and 65 for FEE, one active and one spare. */
#define FEE_BASE (CVM_DFLASH_BASE + 64 * FLASH_PAGE_SZ)
#define FEE_END  (FEE_BASE + 2 * FLASH_PAGE_SZ)

#if FEE_SECTION_LENGTH != FLASH_PAGE_SZ || FEE_END > CVM_DFLASH_BASE + FLASH_BYTES
#error Invalid FEE layout
#endif

static const flash_region_t fee_region = { FEE_BASE, FEE_END - FEE_BASE };

/** @brief Map a checked result to FEE without converting uncertainty into a media observation. */
static Fls_StateType checked_state(flash_result_t status, Fls_StateType failure)
{
	switch (status) {
	case FLASH_OK:
		return FLS_STATE_OK;
	case FLASH_OUTCOME_UNKNOWN:
	case FLASH_QUARANTINED:
		return FLS_STATE_UNKNOW;
	case FLASH_ECC_CORRECTED:
	case FLASH_ECC_UNCORRECTABLE:
	case FLASH_PRIOR_ECC_CORRECTED:
	case FLASH_PRIOR_ECC_UNCORRECTABLE:
		return FLS_STATE_ECC_ERROR;
	default:
		return failure;
	}
}

/** @brief Probe whole phrases. Only a confirmed nonblank range is NOT_WRITABLE. */
static Fls_StateType writable(uint8_t *addr, uint32_t bytes)
{
	flash_blank_t blank;
	flash_result_t status = flash_probe(&fee_region, (uintptr_t)addr, bytes, &blank);
	if (status != FLASH_OK) {
		return checked_state(status, FLS_STATE_READ_BACK_FAIL);
	}
	if (blank == FLASH_BLANK) {
		return FLS_STATE_OK;
	}
	return FLS_STATE_NOT_WRITABLE;
}

/** @brief Program whole phrases; OK means every phrase passed the driver's readback check. */
static Fls_StateType program(uint8_t *addr, uint8_t *data, uint32_t bytes)
{
	flash_result_t status = flash_program(&fee_region, (uintptr_t)addr, data, bytes);
	if (status == FLASH_NOT_ERASED) {
		return FLS_STATE_NOT_WRITABLE;
	}
	return checked_state(status, FLS_STATE_PROGRAM_FAIL);
}

/** @brief Read raw bytes, including all FF. Discard the entire destination on failure. */
static Fls_StateType fetch(uint8_t *addr, uint8_t *data, uint32_t bytes)
{
	flash_result_t status = flash_read_checked(&fee_region, (uintptr_t)addr, data, bytes);
	return checked_state(status, FLS_STATE_READ_BACK_FAIL);
}

/** @brief Erase a FEE-authorized sector. OK means the entire sector was verified blank. */
static Fls_StateType erase_sector(uint8_t *addr)
{
	flash_result_t status = flash_erase_sector(&fee_region, (uintptr_t)addr);
	return checked_state(status, FLS_STATE_ERASE_FAIL);
}

static const Fee_MethodType flash_ops = {program, fetch, erase_sector, writable, cvm_nvm_crc8};
static const Fee_BlockConfigType config = {CVM_NVM_BLOCK, CVM_NVM_RECORD_BYTES};
static Fee_BlockInfoType block_info;
static const Fee_BlockType block = {&config, &block_info};
static Fee_SectorInfoType info[2];
static const Fee_SectorConfigType sectors[] = {
	{(void *)FEE_BASE, (void *)(FEE_BASE + FLASH_PAGE_SZ), 1, &info[0]},
	{(void *)(FEE_BASE + FLASH_PAGE_SZ), (void *)FEE_END, 1, &info[1]},
};
static const Fee_SectorType layout = {2, sectors, 1, &block};
static Fee_JobControlBlockType user_job, sys_job, job;
static Fee_JobsType jobs = {false, &user_job, &sys_job};
static Fee_GcRuntimeType gc; /* Fee_Configure initializes the foreground GC state. */
static Fee_RunTimeType fee_runtime = {.jobs = &jobs, .job = &job, .gcRuntime = &gc};
static uint8_t cache[ALIGN64BYTE(CVM_NVM_RECORD_BYTES)];
static const FeeType fee = {&layout, &flash_ops, &fee_runtime, cache};

static bool write_block(uint16_t id, uint8_t *data, NvmNotificationPtrType notify)
{
	(void)notify;
	return Fee_Write(&fee, id, data, NULL) == FEE_RETURN_OK;
}

static bool read_block(uint16_t id, uint16_t offset, uint8_t *data, NvmNotificationPtrType notify)
{
	(void)notify;
	return Fee_Read(&fee, id, offset, data, NULL) == FEE_RETURN_OK;
}

static NVM_JobResultType result(void)
{
	/* FEE 的枚举值不能直接当成 NVM 结果。FULL 也不能让上层一直等。 */
	switch (Fee_GetJobResult(&fee)) {
	case FEE_JOB_RESULT_OK:
		return NVM_JOB_RESULT_OK;
	case FEE_JOB_RESULT_PENDING:
		return NVM_JOB_RESULT_PENDING;
	case FEE_JOB_RESULT_BL_INCONSISTENT:
		return NVM_JOB_RESULT_BL_INCONSISTENT;
	case FEE_JOB_RESULT_BL_INVALID:
		return NVM_JOB_RESULT_BL_INVALID;
	case FEE_JOB_RESULT_RECOVERED:
		return NVM_JOB_RESULT_RECOVERED;
	case FEE_JOB_RESULT_FULL:
	case FEE_JOB_RESULT_NOT_OK:
	default:
		return NVM_JOB_RESULT_NOT_OK;
	}
}

static Nvm_StatusType status(void)
{
	switch (Fee_GetStatus(&fee)) {
	case FEE_STATUS_UNINIT:
		return NVM_STATUS_UNINIT;
	case FEE_STATUS_IDLE:
		return NVM_STATUS_IDLE;
	case FEE_STATUS_READ:
		return NVM_STATUS_READ;
	case FEE_STATUS_WRITE:
		return NVM_STATUS_WRITE;
	case FEE_STATUS_GC:
		return NVM_STATUS_GC;
	case FEE_STATUS_UNKNOW:
	case FEE_STATUS_ERROR:
	default:
		return NVM_STATUS_ERROR;
	}
}

const Nvm_MethodType nvm_backend_ops = {
	write_block, read_block, cvm_nvm_crc8, result, status
};

void nvm_backend_init(void)
{
	Fee_Configure(&fee);
}

void nvm_backend_update(void)
{
	Fee_MainFunction(&fee);
}
