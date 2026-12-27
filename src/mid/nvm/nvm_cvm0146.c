/**
 * @file    nvm_cvm0146.c
 * @brief   管理产品 NVM 块、队列和前台调度。
 * @details 启动先准备后端，再排队读取。每轮先推进后端，再处理 NVM 请求。
 * @author  binbina <qingbinjia@qq.com>
 */
#include "ulp/sys.h"
#include "nvm_backend.h"
#include "nvm_statemachine.h"

#define BUFFER_BYTES ALIGN8BYTE(CVM_NVM_RECORD_BYTES)

uint8_t cvm_nvm_crc8(void *data, uint32_t length)
{
	const uint8_t *bytes = data;
	uint8_t crc = 0xffU;
	for (uint32_t i = 0U; i < length; ++i) {
		crc ^= bytes[i];
		for (unsigned bit = 0U; bit < 8U; ++bit) {
			if ((crc & 0x80U) != 0U) {
				crc = (uint8_t)((crc << 1) ^ 0x1dU);
			} else {
				crc = (uint8_t)(crc << 1);
			}
		}
	}
	return crc ^ 0xffU;
}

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
const NvmType cvm_nvm = {&table, states, &nvm_backend_ops, &runtime};

void cvm_nvm_init(void)
{
	nvm_backend_init();
	Nvm_Configure(&cvm_nvm);
	Nvm_ReadAll(&cvm_nvm);
}

void cvm_nvm_update(void)
{
	nvm_backend_update();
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
		printf("fee=%d nvm=%d block=%d data=", nvm_backend_ops.getStatus(),
			Nvm_GetStatus(&cvm_nvm), Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK));
		for (unsigned i = 0; i < sizeof(data); ++i) {
			printf("%02X", ram[i]);
		}
		printf("\n");
		return 0;
	}
	if (queue.index || Nvm_GetStatus(&cvm_nvm) != NVM_STATE_IDLE ||
	    nvm_backend_ops.getStatus() != NVM_STATUS_IDLE) {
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
	if (rc != NVM_RETURN_OK) {
		printf("<-1, rejected\n");
		return -1;
	}
	printf("<+0, queued\n");
	return 0;
}

DECLARE_CMD(cmd_nvm) = {"NVM", cmd_nvm_func, "NVM status and RAM mirror, read, write <text>"};
#endif
