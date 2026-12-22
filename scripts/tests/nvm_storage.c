/**
 * @file nvm_storage.c
 * @brief Exercise production NVM/FEE with a two-sector RAM flash device.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nvm_block.h"
#include "nvm_cvm0146.c" /* Inspect the product's private RAM mirror and record address. */

static uint8_t media[FEE_END - FEE_BASE];
static size_t fail_program_at = sizeof media;
static unsigned program_failures;
static unsigned program_calls;
static bool damage_readback;
static bool unreadable_primary;
static unsigned backup_header_reads;
static unsigned damaged_reads;
static const uint8_t payload[CVM_NVM_SIZE] = "0123456789:;<=>?";

static size_t offset_of(const void *address, size_t bytes)
{
    const uintptr_t value = (uintptr_t)address;
    assert(value >= FEE_BASE && value < FEE_END);
    assert(bytes <= FEE_END - value);
    return value - FEE_BASE;
}

int flash_is_blank(const void *address, size_t bytes)
{
    size_t offset = offset_of(address, bytes);
    for (size_t i = 0; i < bytes; ++i) {
        if (media[offset + i] != 0xffU)
            return 0;
    }
    return 1;
}

int flash_Erase(const void *address, size_t pages)
{
    const size_t bytes = pages * FLASH_PAGE_SZ;
    memset(media + offset_of(address, bytes), 0xff, bytes);
    return 0;
}

int flash_Write(const void *address, const void *data, size_t bytes)
{
    const size_t offset = offset_of(address, bytes);
    ++program_calls;
    if (offset == fail_program_at) {
        ++program_failures;
        return -1;
    }
    if (!flash_is_blank(address, bytes))
        return -1;

    memcpy(media + offset, data, bytes);
    return (int)bytes;
}

int flash_Read(void *data, const void *address, size_t bytes)
{
    if (bytes == FEE_SECTOR_HEAD_SIZE) {
        if (unreadable_primary && (uintptr_t)address == FEE_BASE)
            return -1;
        if ((uintptr_t)address == FEE_BASE + FLASH_PAGE_SZ - FEE_SECTOR_HEAD_SIZE)
            ++backup_header_reads;
    }
    memcpy(data, media + offset_of(address, bytes), bytes);
    if (damage_readback && address == block_info.phyAddr && bytes == BUFFER_BYTES) {
        ((uint8_t *)data)[CVM_NVM_SIZE] ^= 1U;
        ++damaged_reads;
    }
    return (int)bytes;
}

static void run_jobs(void)
{
    /* A fixed budget also catches jobs that never reach a terminal state. */
    for (unsigned i = 0; i < 160; ++i)
        cvm_nvm_update();
}

static void start(void)
{
    memset(media, 0xff, sizeof media);
    cvm_nvm_init();
    run_jobs();
}

static void write_payload(uint8_t *value)
{
    assert(Nvm_Write(&cvm_nvm, CVM_NVM_BLOCK, value) == NVM_RETURN_OK);
    run_jobs();
}

static void test_marker(unsigned index, bool backup_copy)
{
    const size_t offsets[] = {FEE_SECTOR_INIT_IDX, FEE_SECTOR_START_HAND_IDX,
                              FEE_SECTOR_END_HAND_IDX, FEE_SECTOR_EN_SECTOR_IDX};
    const unsigned errors[] = {FEE_SECTOR_WRITE_INIT_MARK_ERROR, FEE_SECTOR_WRITE_START_MARK_ERROR,
                               FEE_SECTOR_WRITE_END_MARK_ERROR, FEE_SECTOR_WRITE_EN_MARK_ERROR};
    assert(index < sizeof offsets / sizeof offsets[0]);
    fail_program_at = offsets[index];
    if (backup_copy)
        fail_program_at += FLASH_PAGE_SZ - FEE_SECTOR_HEAD_SIZE;
    start();
    assert(program_failures == 1);
    assert(media[fail_program_at] == 0xffU);
    if (backup_copy)
        assert(flash_is_blank((void *)(uintptr_t)(FEE_BASE + offsets[index]), 8) == 1);
    assert(info[0].errors == errors[index]);
    assert(info[0].status != FEE_SECTOR_ACTIVE);
    assert(Fee_GetStatus(&fee) == FEE_STATUS_ERROR);
    assert(!jobs.accept);

    const unsigned attempts = program_calls;
    uint8_t scratch[BUFFER_BYTES];
    assert(Fee_Read(&fee, CVM_NVM_BLOCK, 0, scratch, NULL) == FEE_RETURN_NOT_OK);
    run_jobs();
    assert(Fee_GetStatus(&fee) == FEE_STATUS_ERROR);
    assert(program_calls == attempts);

    /* Remove the fault; only an explicit re-initialization may reopen FEE. */
    fail_program_at = sizeof media;
    cvm_nvm_init();
    run_jobs();
    assert(Fee_GetStatus(&fee) == FEE_STATUS_IDLE);
    assert(jobs.accept);
    uint8_t value[CVM_NVM_SIZE];
    memcpy(value, payload, sizeof value);
    write_payload(value);
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(memcmp(ram, value, sizeof value) == 0);
}

static void test_storage(const char *mode)
{
    uint8_t value[CVM_NVM_SIZE];
    memcpy(value, payload, sizeof value);
    start();
    assert(Fee_GetStatus(&fee) == FEE_STATUS_IDLE);
    assert(info[0].status == FEE_SECTOR_ACTIVE && jobs.accept);

    damage_readback = strcmp(mode, "readback") == 0;
    write_payload(value);
    if (damage_readback) {
        assert(damaged_reads == 1);
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_INTEGRITY_FAILED);
        assert(memcmp(ram, defaults, sizeof value) == 0);
        damage_readback = false;
        assert(Nvm_ReadAll(&cvm_nvm) == NVM_RETURN_OK);
        run_jobs();
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
        assert(memcmp(ram, value, sizeof value) == 0);
        return;
    }

    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    const size_t offset = offset_of(block_info.phyAddr, RECORD_BYTES);
    assert(memcmp(media + offset, payload, sizeof payload) == 0);
    assert(media[offset + CVM_NVM_SIZE] == 0x0cU); /* Independent known-good stored byte. */
    if (strcmp(mode, "payload") == 0)
        media[offset + 3] ^= 1U;
    if (strcmp(mode, "crc") == 0)
        media[offset + CVM_NVM_SIZE] ^= 1U;

    const unsigned attempts = program_calls;
    assert(Nvm_ReadAll(&cvm_nvm) == NVM_RETURN_OK);
    run_jobs();
    assert(program_calls == attempts); /* A read must not rewrite damaged media. */
    if (strcmp(mode, "good") == 0) {
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
        assert(memcmp(ram, value, sizeof value) == 0);
        return;
    }

    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_INTEGRITY_FAILED);
    assert(memcmp(ram, defaults, sizeof value) == 0);
    uint8_t cached[CVM_NVM_SIZE];
    memset(cached, 0x55, sizeof cached);
    assert(Nvm_Read(&cvm_nvm, CVM_NVM_BLOCK, cached) == NVM_RETURN_OK);
    run_jobs();
    assert(memcmp(cached, defaults, sizeof cached) == 0); /* Cached read, not a media validation. */

    value[1] ^= 4U;
    write_payload(value);
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(Nvm_ReadAll(&cvm_nvm) == NVM_RETURN_OK);
    run_jobs();
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(memcmp(ram, value, sizeof value) == 0);
}

static void test_backup_recovery(void)
{
    uint8_t value[CVM_NVM_SIZE];
    memcpy(value, payload, sizeof value);
    start();
    write_payload(value);
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);

    /* Keep the media; discard the data mirror and index before loading again. */
    memset(ram, 0xa5, sizeof ram);
    block_info.phyAddr = NULL;
    unreadable_primary = true;
    cvm_nvm_init();
    run_jobs();
    assert(backup_header_reads == 1);
    assert(Fee_GetStatus(&fee) == FEE_STATUS_IDLE);
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(memcmp(ram, value, sizeof value) == 0);
}

static void test_no_crc(void)
{
    Nvm_BlockItemType plain = item;
    plain.crc = NVM_CRC_NONE;
    const Nvm_BlockType plain_table = {1, &plain};
    uint8_t record[CVM_NVM_SIZE];
    memcpy(record, payload, sizeof record);
    assert(Nvm_Block_LoadRecord(&plain_table, &ops, 0, 0, record));
    assert(memcmp(ram, record, sizeof record) == 0);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (strncmp(argv[1], "marker", 6) == 0)
        test_marker((unsigned)strtoul(argv[1] + 6, NULL, 10), false);
    else if (strncmp(argv[1], "spare", 5) == 0)
        test_marker((unsigned)strtoul(argv[1] + 5, NULL, 10), true);
    else if (strcmp(argv[1], "backup_recovery") == 0)
        test_backup_recovery();
    else if (strcmp(argv[1], "no_crc") == 0)
        test_no_crc();
    else
        test_storage(argv[1]);

    puts(argv[1]);
    return 0;
}
