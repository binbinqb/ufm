#include "ulp/flash.h"
#include "nvm_cvm0146.h"
#include "nvm_statemachine.h"
#include "fee/fee.h"

/* Reserve DFlash pages 64 and 65 for FEE, one active and one spare. */
#define FEE_BASE (CVM_DFLASH_BASE + 64 * FLASH_PAGE_SZ)
#define FEE_END  (FEE_BASE + 2 * FLASH_PAGE_SZ)
#define RECORD_BYTES (CVM_NVM_SIZE + 1) /* CRC8 */
#define BUFFER_BYTES ALIGN8BYTE(RECORD_BYTES)

#if FEE_SECTION_LENGTH != FLASH_PAGE_SZ || FEE_END > CVM_DFLASH_BASE + FLASH_BYTES
#error Invalid FEE layout
#endif

static int in_partition(uint8_t *addr, uint32_t n)
{
	uintptr_t a = (uintptr_t)addr;
	return a >= FEE_BASE && a < FEE_END && n && n <= FEE_END - a;
}

static Fls_StateType writable(uint8_t *addr, uint32_t n)
{
	return in_partition(addr, n) && flash_is_blank(addr, n) == 1 ?
		FLS_STATE_OK : FLS_STATE_NOT_WRITABLE;
}

static Fls_StateType program(uint8_t *addr, uint8_t *data, uint32_t n)
{
	if (writable(addr, n) != FLS_STATE_OK)
		return FLS_STATE_NOT_WRITABLE;
	return flash_Write(addr, data, n) == (int)n ? FLS_STATE_OK : FLS_STATE_PROGRAM_FAIL;
}

static Fls_StateType fetch(uint8_t *addr, uint8_t *data, uint32_t n)
{
	if (!in_partition(addr, n))
		return FLS_STATE_READ_BACK_FAIL;
	if (flash_is_blank(addr, n) == 1)
		return FLS_STATE_NOT_WRITTEN;
	return flash_Read(data, addr, n) == (int)n ? FLS_STATE_OK : FLS_STATE_ECC_ERROR;
}

static Fls_StateType erase_sector(uint8_t *addr)
{
	return in_partition(addr, FLASH_PAGE_SZ) && !flash_Erase(addr, 1) ?
		FLS_STATE_OK : FLS_STATE_ERASE_FAIL;
}

static uint8_t crc8(void *data, uint32_t n)
{
	uint8_t *p = data, crc = 0xff;
	while (n--) {
		crc ^= *p++;
		for (int i = 0; i < 8; ++i)
			crc = (crc << 1) ^ ((crc & 0x80) ? 0x1d : 0);
	}
	return crc ^ 0xff;
}

static const Fee_MethodType flash_ops = {program, fetch, erase_sector, writable, crc8};
static const Fee_BlockConfigType config = {CVM_NVM_BLOCK, RECORD_BYTES};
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
static Fee_GcRuntimeType gc = {.gcFsm = FEE_GC_INIT, .copyFsm = FEE_GC_COPY_WRITE_MARK};
static Fee_RunTimeType fee_runtime = {.jobs = &jobs, .job = &job, .gcRuntime = &gc};
static uint8_t cache[ALIGN64BYTE(BUFFER_BYTES)];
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
	return (NVM_JobResultType)Fee_GetJobResult(&fee);
}

static Nvm_StatusType status(void)
{
	return (Nvm_StatusType)Fee_GetStatus(&fee);
}

static const Nvm_MethodType ops = {write_block, read_block, crc8, result, status};
static const uint8_t defaults[CVM_NVM_SIZE];
static uint8_t ram[BUFFER_BYTES], temp[BUFFER_BYTES];
static const Nvm_BlockBuffType buffers = {defaults, ram};
static Nvm_BlockInfoType state;
static const Nvm_BlockItemType item = {
	CVM_NVM_BLOCK, CVM_NVM_SIZE, NVM_BLOCK_NORMAL, 1, true,
	NVM_CRC8, 1, &buffers, &state, temp
};
static const Nvm_BlockType table = {1, &item};
static const Nvm_StateMachineType states[] = {
	[NVM_STATE_IDLE] = {NULL, Nvm_StateMachine_Idle},
	[NVM_STATE_READ] = {Nvm_StateMachine_Read_Entry, Nvm_StateMachine_Read},
	[NVM_STATE_WRITE] = {Nvm_StateMachine_Write_Entry, Nvm_StateMachine_Write},
	[NVM_STATE_READALL] = {Nvm_StateMachine_ReadAll_Entry, Nvm_StateMachine_ReadAll},
	[NVM_STATE_WRITEALL] = {Nvm_StateMachine_WriteAll_Entry, Nvm_StateMachine_WriteAll},
	[NVM_STATE_ERASE] = {Nvm_StateMachine_Erase_Entry, Nvm_StateMachine_Erase},
	[NVM_STATE_ERASEALL] = {Nvm_StateMachine_EraseAll_Entry, Nvm_StateMachine_EraseAll},
};
static Nvm_QueueMemberType members[4];
static Nvm_QueueType queue = {0, 4, members};
static Nvm_RunTimeType runtime = {
	.queue = &queue,
	.eraseJob = &(Nvm_EraseJobType){0},
	.readJob = &(Nvm_ReadJobType){0},
	.writeJob = &(Nvm_WriteJobType){0},
	.readAllJob = &(Nvm_ReadAllJobType){0},
	.writeAllJob = &(Nvm_WriteAllJobType){0},
	.eraseAllJob = &(Nvm_EraseAllJobType){0},
	.immediateReadJob = &(Nvm_ImmediateReadJobType){0},
	.immediateWriteJob = &(Nvm_ImmediateWriteJobType){0},
};
const NvmType cvm_nvm = {&table, states, &ops, &runtime};

void cvm_nvm_init(void)
{
	Fee_Configure(&fee);
	Nvm_Configure(&cvm_nvm);
	Nvm_ReadAll(&cvm_nvm);
}

void cvm_nvm_update(void)
{
	Fee_MainFunction(&fee);
	Nvm_MainFunction(&cvm_nvm);
}

#if CONFIG_LIB_SHELL == 1 && CONFIG_NVM_CMD == 1
#include "shell/cmd.h"
#include <string.h>

/* Jobs retain their buffer until completion. Never reuse it while busy. */
static int cmd_nvm_func(int argc, char **argv)
{
	static uint8_t data[CVM_NVM_SIZE];
	if (argc == 1) {
		printf("fee=%d nvm=%d block=%d data=", Fee_GetStatus(&fee),
			Nvm_GetStatus(&cvm_nvm), Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK));
		for (unsigned i = 0; i < sizeof(data); ++i)
			printf("%02X", ram[i]);
		printf("\n");
		return 0;
	}
	if (queue.index || Nvm_GetStatus(&cvm_nvm) != NVM_STATE_IDLE ||
	    Fee_GetStatus(&fee) != FEE_STATUS_IDLE) {
		printf("<-1, NVM busy or unavailable\n");
		return -1;
	}
	Nvm_ReturnType rc;
	if (argc == 2 && !strcmp(argv[1], "read")) {
		rc = Nvm_Read(&cvm_nvm, CVM_NVM_BLOCK, data);
	} else if (argc == 3 && !strcmp(argv[1], "write") && strlen(argv[2]) <= sizeof(data)) {
		memset(data, 0, sizeof(data));
		memcpy(data, argv[2], strlen(argv[2]));
		rc = Nvm_Write(&cvm_nvm, CVM_NVM_BLOCK, data);
	} else {
		printf("NVM [read|write <text up to 16 bytes>]\n");
		return -1;
	}
	printf("%s\n", rc == NVM_RETURN_OK ? "<+0, queued" : "<-1, rejected");
	return rc == NVM_RETURN_OK ? 0 : -1;
}

DECLARE_CMD(cmd_nvm) = {"NVM", cmd_nvm_func, "NVM status and RAM mirror, read, write <text>"};
#endif
