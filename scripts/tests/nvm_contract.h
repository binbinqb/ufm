/**
 * @file nvm_contract.h
 * @brief RAM-only contract checks for the host fixture and isolated EVB.
 * @details Include after the private CVM0146 binding. Never execute Flash callbacks.
 * @author OpenAI Codex
 * @date 2026-12-27
 */
#ifndef TEST_NVM_CONTRACT_H
#define TEST_NVM_CONTRACT_H
#include <string.h>

static unsigned contract_writes;
static unsigned contract_reads;
static NVM_JobResultType contract_reply;
static Nvm_StatusType contract_status;

static bool contract_write(uint16_t id, uint8_t *bytes, NvmNotificationPtrType notify)
{
    (void)id;
    (void)bytes;
    (void)notify;
    ++contract_writes;
    return true;
}

static bool contract_read(uint16_t id, uint16_t offset, uint8_t *bytes, NvmNotificationPtrType notify)
{
    (void)id;
    (void)offset;
    (void)notify;
    ++contract_reads;
    memset(bytes, 0x52, CVM_NVM_SIZE);
    bytes[CVM_NVM_SIZE] = cvm_nvm_crc8(bytes, CVM_NVM_SIZE);
    return true;
}

static NVM_JobResultType contract_result(void)
{
    return contract_reply;
}

static Nvm_StatusType contract_get_status(void)
{
    return contract_status;
}

static bool contract_drain(const NvmType *obj)
{
    for (unsigned i = 0; i < 64U; ++i) {
        Nvm_MainFunction(obj);
        if (queue.index == 0U && Nvm_GetStatus(obj) == NVM_STATE_IDLE) {
            return true;
        }
    }
    return false;
}

#define CHECK_CONTRACT(condition) do { if (!(condition)) { return __LINE__; } } while (0)

static int test_nvm_contract(void)
{
    static const Nvm_MethodType methods = {
        contract_write, contract_read, cvm_nvm_crc8, contract_result, contract_get_status
    };
    NvmType obj = cvm_nvm;
    obj.method = &methods;
    uint8_t bytes[CVM_NVM_SIZE];
    memset(bytes, 0x42, sizeof(bytes));
    contract_reads = 0U;
    contract_writes = 0U;
    Nvm_Configure(&obj);

    fee_runtime.jobResult = FEE_JOB_RESULT_FULL;
    CHECK_CONTRACT(result() == NVM_JOB_RESULT_NOT_OK);
    fee_runtime.jobResult = (Fee_JobResultType)99;
    CHECK_CONTRACT(result() == NVM_JOB_RESULT_NOT_OK);
    fee_runtime.mainFunFsm = FEE_MAIN_FUN_FSM_INITIALIZATION;
    CHECK_CONTRACT(status() == NVM_STATUS_UNINIT);
    fee_runtime.mainFunFsm = 99;
    CHECK_CONTRACT(status() == NVM_STATUS_ERROR);

    /* 初始化未结束不能下发请求。恢复记录需要通过产品 CRC。 */
    contract_status = NVM_STATUS_UNINIT;
    contract_reply = NVM_JOB_RESULT_RECOVERED;
    CHECK_CONTRACT(Nvm_ReadAll(&obj) == NVM_RETURN_OK);
    Nvm_MainFunction(&obj);
    CHECK_CONTRACT(queue.index == 1U && contract_reads == 0U);
    contract_status = NVM_STATUS_IDLE;
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(Nvm_GetBlockStatus(&obj, CVM_NVM_BLOCK) == NVM_REQ_OK);
    CHECK_CONTRACT(ram[0] == 0x52 && contract_reads == 1U);

    /* 已受理后丢失结果。不能重发，也不能把恢复读当成写成功。 */
    contract_reply = NVM_JOB_RESULT_PENDING;
    CHECK_CONTRACT(Nvm_Write(&obj, CVM_NVM_BLOCK, bytes) == NVM_RETURN_OK);
    for (unsigned i = 0; i < 10U; ++i) {
        Nvm_MainFunction(&obj);
    }
    CHECK_CONTRACT(contract_writes == 1U && queue.index == 1U);
    contract_status = NVM_STATUS_UNKNOW;
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(Nvm_GetBlockStatus(&obj, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
    CHECK_CONTRACT(contract_writes == 1U && contract_reads == 1U);
    CHECK_CONTRACT(Nvm_Write(&obj, CVM_NVM_BLOCK, bytes) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(contract_writes == 1U);

    contract_status = NVM_STATUS_IDLE;
    contract_reply = NVM_JOB_RESULT_RECOVERED;
    CHECK_CONTRACT(Nvm_Write(&obj, CVM_NVM_BLOCK, bytes) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(Nvm_GetBlockStatus(&obj, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
    CHECK_CONTRACT(contract_writes == 2U && contract_reads == 1U);

    /* 模拟失败后仍有 CRC 正确的旧镜像，普通读和批量写都不能使用。 */
    contract_reply = (NVM_JobResultType)99;
    CHECK_CONTRACT(Nvm_ReadAll(&obj) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(state.restoreFailed && contract_reads == 2U);
    memset(ram, 0x61, CVM_NVM_SIZE);
    ram[CVM_NVM_SIZE] = cvm_nvm_crc8(ram, CVM_NVM_SIZE);
    CHECK_CONTRACT(Nvm_Read(&obj, CVM_NVM_BLOCK, bytes) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(bytes[0] == 0x42 && Nvm_GetBlockStatus(&obj, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
    CHECK_CONTRACT(Nvm_WriteAll(&obj) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(contract_writes == 2U && state.restoreFailed);

    contract_reply = NVM_JOB_RESULT_OK;
    CHECK_CONTRACT(Nvm_ReadAll(&obj) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(!state.restoreFailed && ram[0] == 0x52);
    CHECK_CONTRACT(Nvm_WriteAll(&obj) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(contract_writes == 3U);

    /* 即便恢复记录内容恰好匹配，也不能据此确认新写入。 */
    memset(bytes, 0x52, sizeof(bytes));
    CHECK_CONTRACT(Nvm_Write(&obj, CVM_NVM_BLOCK, bytes) == NVM_RETURN_OK);
    for (unsigned i = 0; i < 32U && contract_reads == 3U; ++i) {
        Nvm_MainFunction(&obj);
    }
    CHECK_CONTRACT(contract_reads == 4U && contract_writes == 4U);
    contract_reply = NVM_JOB_RESULT_RECOVERED;
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(state.restoreFailed && Nvm_GetBlockStatus(&obj, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
    CHECK_CONTRACT(Nvm_WriteAll(&obj) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(contract_writes == 4U);

    /* 恢复默认值的写失败，不能靠旧记录或 ROM 默认值伪造成功。 */
    contract_reply = NVM_JOB_RESULT_OK;
    CHECK_CONTRACT(Nvm_ReadAll(&obj) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(ram[0] == 0x52 && contract_reads == 5U);
    contract_reply = NVM_JOB_RESULT_NOT_OK;
    CHECK_CONTRACT(Nvm_Erase(&obj, CVM_NVM_BLOCK) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(Nvm_GetBlockStatus(&obj, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
    CHECK_CONTRACT(contract_reads == 5U && ram[0] == 0x52);
    CHECK_CONTRACT(Nvm_EraseAll(&obj) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(Nvm_GetBlockStatus(&obj, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
    CHECK_CONTRACT(contract_reads == 5U && ram[0] == 0x52);
    contract_reply = NVM_JOB_RESULT_OK;
    CHECK_CONTRACT(Nvm_Erase(&obj, CVM_NVM_BLOCK) == NVM_RETURN_OK);
    CHECK_CONTRACT(contract_drain(&obj));
    CHECK_CONTRACT(contract_reads == 6U && contract_writes == 7U);
    CHECK_CONTRACT(Nvm_GetBlockStatus(&obj, CVM_NVM_BLOCK) == NVM_REQ_INTEGRITY_FAILED);
    return 0;
}

#undef CHECK_CONTRACT
#endif
