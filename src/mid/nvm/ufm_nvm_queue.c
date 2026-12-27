/**
 * @file ufm_nvm_queue.c
 * @brief 前台独占的 NVM 请求队列。index 是有效请求数，队首固定在下标 0。
 * @details
 *   执行中 | 等待 A | 等待 B | 空位
 *   锁定的队首不参与排序。数值小的优先，同级请求按入队顺序执行。
 *   正常完成移除队首，取消只移除未锁定的队尾。
 */
#include "nvm_queue.h"

/** @brief 清除旧请求，避免空槽继续持有调用者的数据指针。 */
static void clear_slot(Nvm_QueueMemberType *slot)
{
    slot->blockIdx = UINT16_MAX;
    slot->datasetIdx = UINT16_MAX;
    slot->op = FEE_STATE_INVALID;
    slot->priority = UINT8_MAX;
    slot->state = NVM_QUEUEMEMBERSTATE_UNUSED;
    slot->databuff = NULL;
}

void Nvm_Queue_Init(Nvm_QueueType *queue)
{
    queue->index = 0U;
    for (unsigned i = 0U; i < queue->memberNum; ++i) {
        clear_slot(&queue->members[i]);
    }
}

void Nvm_Queue_InitMember(Nvm_QueueMemberType *member, uint16_t blockIdx,
    uint16_t datasetIdx, Nvm_stateType op, uint8_t priority, uint8_t *data)
{
    member->blockIdx = blockIdx;
    member->datasetIdx = datasetIdx;
    member->op = op;
    member->priority = priority;
    member->state = NVM_QUEUEMEMBERSTATE_USED;
    member->databuff = data;
}

Nvm_ReturnType Nvm_Queue_CheckFull(Nvm_QueueType *queue)
{
    if (queue->index >= queue->memberNum) {
        return NVM_RETURN_OK;
    }
    return NVM_RETURN_NOT_OK;
}

Nvm_ReturnType Nvm_Queue_CheckEmpty(Nvm_QueueType *queue)
{
    if (queue->index == 0U) {
        return NVM_RETURN_OK;
    }
    return NVM_RETURN_NOT_OK;
}

void Nvm_Queue_Insert(Nvm_QueueType *queue, Nvm_QueueMemberType *member)
{
    if (Nvm_Queue_CheckFull(queue) == NVM_RETURN_OK) {
        return;
    }

    /* 从空位往前找，低优先级的请求依次后移。空队列直接写第 0 项。 */
    uint16_t pos = queue->index;
    while (pos > 0U) {
        const Nvm_QueueMemberType *previous = &queue->members[pos - 1U];
        if (previous->state == NVM_QUEUEMEMBERSTATE_LOCK) {
            break;
        }
        if (previous->priority <= member->priority) {
            break;
        }
        queue->members[pos] = *previous;
        --pos;
    }
    queue->members[pos] = *member;
    queue->members[pos].state = NVM_QUEUEMEMBERSTATE_USED;
    ++queue->index;
}

void Nvm_Queue_RemoveLastItem(Nvm_QueueType *queue)
{
    /* 连续取消时，先检查是否还有任务，再计算队尾下标。 */
    if (queue->index == 0U || queue->index > queue->memberNum) {
        return;
    }
    Nvm_QueueMemberType *last = &queue->members[queue->index - 1U];
    if (last->state == NVM_QUEUEMEMBERSTATE_LOCK) {
        return;
    }
    clear_slot(last);
    --queue->index;
}

void Nvm_Queue_RemoveFirstItem(Nvm_QueueType *queue)
{
    if (queue->index == 0U || queue->index > queue->memberNum) {
        return;
    }
    for (uint16_t i = 1U; i < queue->index; ++i) {
        queue->members[i - 1U] = queue->members[i];
    }
    --queue->index;
    clear_slot(&queue->members[queue->index]);
}
