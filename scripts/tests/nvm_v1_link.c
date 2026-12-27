/**
 * @file nvm_v1_link.c
 * @brief 通过公开接口验证单独编译的 V1 绑定。仅用 RAM 模拟两页 Flash。
 */
#include "ulp/sys.h"
#include "ulp/flash.h"
#include "nvm_cvm0146.h"
#include "nvm_queue.h"
#include <string.h>

#define BASE (CVM_DFLASH_BASE + 64U * FLASH_PAGE_SZ)
static uint8_t media[2U * FLASH_PAGE_SZ];
static unsigned changes;

static bool valid(const flash_region_t *region, uintptr_t addr, size_t bytes)
{
    if (region->start != BASE || region->bytes != sizeof(media)) {
        return false;
    }
    if (addr < BASE || bytes == 0U || bytes > sizeof(media)) {
        return false;
    }
    return addr - BASE <= sizeof(media) - bytes;
}

flash_result_t flash_read_checked(const flash_region_t *region, uintptr_t addr,
    void *dst, size_t bytes)
{
    if (!valid(region, addr, bytes)) {
        return FLASH_IO;
    }
    memcpy(dst, &media[addr - BASE], bytes);
    return FLASH_OK;
}

flash_result_t flash_probe(const flash_region_t *region, uintptr_t addr,
    size_t bytes, flash_blank_t *blank)
{
    if (!valid(region, addr, bytes) || addr % 8U || bytes % 8U) {
        return FLASH_IO;
    }
    *blank = FLASH_BLANK;
    for (size_t i = 0; i < bytes; ++i) {
        if (media[addr - BASE + i] != 0xffU) {
            *blank = FLASH_NONBLANK;
            break;
        }
    }
    return FLASH_OK;
}

flash_result_t flash_program(const flash_region_t *region, uintptr_t addr,
    const void *src, size_t bytes)
{
    flash_blank_t blank;
    if (flash_probe(region, addr, bytes, &blank) != FLASH_OK) {
        return FLASH_IO;
    }
    if (blank != FLASH_BLANK) {
        return FLASH_NOT_ERASED;
    }
    ++changes;
    memcpy(&media[addr - BASE], src, bytes);
    return FLASH_OK;
}

flash_result_t flash_erase_sector(const flash_region_t *region, uintptr_t addr)
{
    if (!valid(region, addr, FLASH_PAGE_SZ) || addr % FLASH_PAGE_SZ) {
        return FLASH_IO;
    }
    ++changes;
    memset(&media[addr - BASE], 0xff, FLASH_PAGE_SZ);
    return FLASH_OK;
}

static void advance(void)
{
    for (unsigned i = 0; i < 160U; ++i) {
        cvm_nvm_update();
    }
}

/** @brief 队首执行时不允许插队，同级任务保持原顺序。 */
static bool queue_boundaries(void)
{
    Nvm_QueueMemberType slots[4];
    Nvm_QueueType queue = {0U, 4U, slots};
    Nvm_QueueMemberType request;
    uint8_t data = 0U;
    Nvm_Queue_Init(&queue);
    Nvm_Queue_RemoveFirstItem(&queue);
    Nvm_Queue_RemoveLastItem(&queue);
    if (queue.index != 0U) {
        return false;
    }
    Nvm_Queue_InitMember(&request, 0U, 0U, NVM_STATE_WRITE, 3U, &data);
    Nvm_Queue_Insert(&queue, &request);
    slots[0].state = NVM_QUEUEMEMBERSTATE_LOCK;
    Nvm_Queue_RemoveLastItem(&queue);
    if (queue.index != 1U) {
        return false;
    }
    request.blockIdx = 1U;
    Nvm_Queue_Insert(&queue, &request);
    request.priority = 1U;
    for (uint16_t i = 2U; i <= 4U; ++i) {
        request.blockIdx = i;
        Nvm_Queue_Insert(&queue, &request);
    }
    if (queue.index != 4U || slots[0].blockIdx != 0U || slots[3].blockIdx != 1U) {
        return false;
    }
    Nvm_Queue_RemoveLastItem(&queue);
    Nvm_Queue_RemoveFirstItem(&queue);
    if (queue.index != 2U || slots[0].blockIdx != 2U || slots[1].blockIdx != 3U) {
        return false;
    }
    return slots[2].databuff == NULL && slots[3].databuff == NULL;
}

/** @brief 返回首个失败行号，零表示写入、重新初始化和读取成功。 */
int main(void)
{
    uint8_t value[CVM_NVM_SIZE];
    uint8_t result[CVM_NVM_SIZE] = {0};
    if (!queue_boundaries()) {
        return __LINE__;
    }
    memset(media, 0xff, sizeof(media));
    cvm_nvm_init();
    advance();
    /* ReadAll 已完成，连续两次取消空队列不能触碰相邻内存。 */
    Nvm_CancelJob(&cvm_nvm);
    Nvm_CancelJob(&cvm_nvm);
    if (cvm_nvm.runtime->queue->index != 0U) {
        return __LINE__;
    }
    /* 写满第一页并触发搬运，每次必须等回读确认后才能复用缓冲。 */
    for (unsigned i = 1U; i <= 40U; ++i) {
        memset(value, (int)i, sizeof(value));
        unsigned previous = changes;
        if (Nvm_Write(&cvm_nvm, CVM_NVM_BLOCK, value) != NVM_RETURN_OK) {
            return __LINE__;
        }
        advance();
        if (changes == previous || Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) != NVM_REQ_OK) {
            return __LINE__;
        }
    }
    if (media[FLASH_PAGE_SZ] == 0xffU) {
        return __LINE__;
    }
    unsigned before = changes;
    cvm_nvm_init();
    advance();
    if (Nvm_Read(&cvm_nvm, CVM_NVM_BLOCK, result) != NVM_RETURN_OK) {
        return __LINE__;
    }
    advance();
    if (changes != before || Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) != NVM_REQ_OK) {
        return __LINE__;
    }
    if (memcmp(value, result, sizeof(value)) != 0) {
        return __LINE__;
    }
    return 0;
}
