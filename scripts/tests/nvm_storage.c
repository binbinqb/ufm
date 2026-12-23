/**
 * @file nvm_storage.c
 * @brief Exercise production NVM/FEE with a two-sector RAM flash device.
 * @details Single-block tests use the EVB configuration. The redundant-pair test explicitly
 *          supplies two synthetic block descriptors; it is not an EVB capability claim.
 * @author binbina <qingbinjia@qq.com>
 */
#ifdef NDEBUG
#error NVM storage regressions require active assertions
#endif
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
static bool unreadable_record;
static unsigned unreadable_records;
static unsigned record_reads;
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
    if (address == block_info.phyAddr && bytes == BUFFER_BYTES) {
        ++record_reads;
    }
    if (unreadable_record && address == block_info.phyAddr && bytes == BUFFER_BYTES) {
        ++unreadable_records;
        return -1;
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

/** @brief Store only simulated flash; a new process must reconstruct its own RAM and index. */
static void save_media(const char *path)
{
    FILE *file = fopen(path, "wb");
    assert(file != NULL && fwrite(media, 1, sizeof media, file) == sizeof media);
    assert(fclose(file) == 0);
}

static void restore_media(const char *path, uint8_t expected)
{
    uint8_t expected_value[CVM_NVM_SIZE];
    FILE *file = fopen(path, "rb");
    assert(file != NULL && fread(media, 1, sizeof media, file) == sizeof media);
    assert(fgetc(file) == EOF && fclose(file) == 0);
    assert(block_info.phyAddr == NULL); /* Fresh process, not the live RAM index. */
    cvm_nvm_init();
    run_jobs();
    memset(expected_value, expected, sizeof expected_value);
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(memcmp(ram, expected_value, sizeof expected_value) == 0);
}

/** @brief Stop the simulated FEE at a specific point while retaining its real job/result state. */
static bool interrupt_fee(const char *mode)
{
    if (strcmp(mode, "fee-unavailable") == 0) {
        fee_runtime.mainFunFsm = FEE_MAIN_FUN_FSM_ERROR;
        return true;
    }
    if (strcmp(mode, "busy-to-error") == 0) {
        Nvm_MainFunction(&cvm_nvm); /* Select the immediate write. */
        fee_runtime.mainFunFsm = FEE_MAIN_FUN_FSM_GC;
        Nvm_MainFunction(&cvm_nvm); /* One busy observation; no fabricated GC or flash writes. */
        assert(runtime.immediateWriteJob->job == NVM_IMMEDIATEWRITEFSM_WAITMANAGE);
        fee_runtime.mainFunFsm = FEE_MAIN_FUN_FSM_ERROR;
        return true;
    }
    const bool write_accepted = strcmp(mode, "pending-write-error") == 0;
    const bool before_read = strcmp(mode, "before-read-error") == 0;
    const bool read_accepted = strcmp(mode, "pending-read-error") == 0;
    if (!write_accepted && !before_read && !read_accepted) {
        return false;
    }
    for (unsigned i = 0; i < 40U; ++i) {
        cvm_nvm_update();
        const NVM_WriteFsmType phase = runtime.writeJob->job;
        if (write_accepted && phase == NVM_WRITEFSM_IMMEDIATE &&
            runtime.immediateWriteJob->job == NVM_IMMEDIATEWRITEFSM_WMF) {
            break;
        }
        if (before_read && phase == NVM_WRITEFSM_READBACK &&
            runtime.immediateReadJob->job == NVM_IMMEDIATEREADFSM_MAIN) {
            break;
        }
        if (read_accepted && phase == NVM_WRITEFSM_READBACK &&
            runtime.immediateReadJob->job == NVM_IMMEDIATEREADFSM_WMF) {
            break;
        }
        assert(i < 39U);
    }
    fee_runtime.mainFunFsm = FEE_MAIN_FUN_FSM_ERROR;
    return true;
}

static void test_immediate_result(const char *mode, const char *image)
{
    uint8_t a[CVM_NVM_SIZE], b[CVM_NVM_SIZE], c[CVM_NVM_SIZE];
    memset(a, 'A', sizeof a);
    memset(b, 'B', sizeof b);
    memset(c, 'C', sizeof c);
    start();
    write_payload(a);
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(memcmp(ram, a, sizeof a) == 0);

    Nvm_BlockState expected = NVM_REQ_OK;
    const uint8_t *expected_mirror = b;
    unsigned expected_reads = 0U;
    const unsigned before = program_calls;
    const unsigned reads_before = record_reads;
    if (strcmp(mode, "write-data") == 0) {
        fail_program_at = offset_of(fee_runtime.activeSector->info->remAddr, BUFFER_BYTES);
        expected = NVM_REQ_NOT_OK;
        expected_mirror = a;
    } else if (strcmp(mode, "write-index") == 0) {
        fail_program_at = offset_of(fee_runtime.activeSector->info->headInfoAddr, FEE_BLOCK_HEAD_INFO_SIZE);
        expected = NVM_REQ_NOT_OK;
        expected_mirror = a;
    } else if (strcmp(mode, "read-io") == 0 || strcmp(mode, "read-crc") == 0) {
        expected_reads = 1U;
        unreadable_record = strcmp(mode, "read-io") == 0;
        damage_readback = !unreadable_record;
        expected = NVM_REQ_INTEGRITY_FAILED;
        expected_mirror = defaults;
    } else if (strcmp(mode, "pending-read-error") == 0 || strcmp(mode, "before-read-error") == 0) {
        expected = NVM_REQ_NOT_OK;
        expected_mirror = defaults;
    } else if (strcmp(mode, "fee-unavailable") == 0 || strcmp(mode, "busy-to-error") == 0 ||
               strcmp(mode, "pending-write-error") == 0) {
        expected = NVM_REQ_NOT_OK;
        expected_mirror = a;
    } else if (strcmp(mode, "refuse-submit") == 0) {
        jobs.accept = false;
        expected = NVM_REQ_NOT_OK;
        expected_mirror = a;
    } else {
        assert(strcmp(mode, "write-ok") == 0);
        expected_reads = 1U;
    }

    assert(Nvm_Write(&cvm_nvm, CVM_NVM_BLOCK, b) == NVM_RETURN_OK); /* Enqueued, not durable. */
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK); /* Still the prior A result. */
    cvm_nvm_update(); /* Idle -> Write_Entry: public state becomes pending. */
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_PENDING);
    const bool force_recovery = interrupt_fee(mode);
    run_jobs();
    assert(queue.index == 0U && Nvm_GetStatus(&cvm_nvm) == NVM_STATE_IDLE);
    const Nvm_BlockState actual = Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK);
    printf("%s: result=%u expected=%u mirror[0]=%u writes=%u program-fail=%u read-io=%u read-crc=%u\n",
           mode, (unsigned)actual, (unsigned)expected, (unsigned)ram[0], program_calls - before,
           program_failures, unreadable_records, damaged_reads);
    fflush(stdout);
    save_media(image);
    assert(actual == expected && memcmp(ram, expected_mirror, sizeof a) == 0);
    assert(record_reads - reads_before == expected_reads);
    assert(program_failures == (unsigned)(fail_program_at != sizeof media));
    assert(unreadable_records == (unsigned)unreadable_record);
    assert(damaged_reads == (unsigned)damage_readback);
    if (!jobs.accept) {
        assert(program_calls == before);
    }

    /* The failed job must not poison the next job. This in-boot check is not a GC/recovery proof. */
    fail_program_at = sizeof media;
    damage_readback = false;
    unreadable_record = false;
    jobs.accept = true;
    if (force_recovery) {
        cvm_nvm_init(); /* Recover the unavailable FEE before any subsequent user request. */
        run_jobs();
    }
    write_payload(c);
    assert(queue.index == 0U && Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(memcmp(ram, c, sizeof c) == 0);
}

static void drain_deferred(const NvmType *nvm)
{
    for (unsigned i = 0; i < 160; ++i) {
        Fee_MainFunction(&fee);
        Nvm_MainFunction(nvm);
    }
    assert(Nvm_GetStatus(nvm) == NVM_STATE_IDLE && queue.index == 0U);
}

/** @brief The non-immediate variant acknowledges a RAM update; WriteAll requests persistence. */
static void test_deferred(const char *before_flush, const char *after_flush)
{
    uint8_t a[CVM_NVM_SIZE], b[CVM_NVM_SIZE];
    Nvm_BlockItemType deferred_item = item;
    deferred_item.immediate = false;
    const Nvm_BlockType deferred_table = {1U, &deferred_item};
    const NvmType deferred = {&deferred_table, states, &ops, &runtime};
    memset(a, 'A', sizeof a);
    memset(b, 'B', sizeof b);
    start();
    write_payload(a);

    const unsigned before = program_calls;
    assert(Nvm_Write(&deferred, CVM_NVM_BLOCK, b) == NVM_RETURN_OK);
    drain_deferred(&deferred);
    assert(Nvm_GetBlockStatus(&deferred, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(memcmp(ram, b, sizeof b) == 0 && program_calls == before);
    save_media(before_flush);
    assert(Nvm_WriteAll(&deferred) == NVM_RETURN_OK);
    drain_deferred(&deferred);
    assert(Nvm_GetBlockStatus(&deferred, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(program_calls > before);
    save_media(after_flush);
}

/* This component test adds a second block descriptor, not a second flash device. */
static Fee_BlockInfoType backup_info;
static const Fee_BlockConfigType backup_config = {CVM_NVM_BLOCK + 1U, RECORD_BYTES};
static const Fee_BlockType pair_blocks[] = {{&config, &block_info}, {&backup_config, &backup_info}};
static const Fee_SectorType pair_layout = {2U, sectors, 2U, pair_blocks};
static const FeeType pair_fee = {&pair_layout, &flash_ops, &fee_runtime, cache};

static bool pair_write(uint16_t id, uint8_t *data, NvmNotificationPtrType unused)
{
    (void)unused;
    return Fee_Write(&pair_fee, id, data, NULL) == FEE_RETURN_OK;
}

static bool pair_read(uint16_t id, uint16_t offset, uint8_t *data, NvmNotificationPtrType unused)
{
    (void)unused;
    return Fee_Read(&pair_fee, id, offset, data, NULL) == FEE_RETURN_OK;
}

static void drain_pair(const NvmType *nvm)
{
    for (unsigned i = 0; i < 160U; ++i) {
        Fee_MainFunction(&pair_fee);
        Nvm_MainFunction(nvm);
    }
    assert(queue.index == 0U && Nvm_GetStatus(nvm) == NVM_STATE_IDLE);
}

/** @brief A failed primary read must not substitute its repaired scratch data for the backup request. */
static void test_redundant_write(void)
{
    uint8_t backup_ram[BUFFER_BYTES] = {0};
    Nvm_BlockInfoType pair_state[2] = {0};
    const Nvm_BlockBuffType pair_buffers[] = {{defaults, ram}, {defaults, backup_ram}};
    const Nvm_BlockItemType pair_item = {
        CVM_NVM_BLOCK, CVM_NVM_SIZE, NVM_BLOCK_REDUNDANT, 2U, true,
        NVM_CRC8, 1U, pair_buffers, pair_state, temp
    };
    const Nvm_BlockType pair_table = {1U, &pair_item};
    /* Both Fee descriptors use the same fee_runtime: result/status are unchanged. */
    const Nvm_MethodType pair_ops = {pair_write, pair_read, crc8, result, status};
    const NvmType pair = {&pair_table, states, &pair_ops, &runtime};
    uint8_t a[CVM_NVM_SIZE], b[CVM_NVM_SIZE];
    memset(media, 0xff, sizeof media);
    memset(a, 'A', sizeof a);
    memset(b, 'B', sizeof b);
    Fee_Configure(&pair_fee);
    Nvm_Configure(&pair);
    drain_pair(&pair);
    assert(Nvm_Write(&pair, CVM_NVM_BLOCK, a) == NVM_RETURN_OK);
    drain_pair(&pair);
    assert(memcmp(ram, a, sizeof a) == 0 && memcmp(backup_ram, a, sizeof a) == 0);

    unreadable_record = true; /* Only the primary record read is rejected. */
    assert(Nvm_Write(&pair, CVM_NVM_BLOCK, b) == NVM_RETURN_OK);
    drain_pair(&pair);
    assert(unreadable_records == 1U);
    assert(Nvm_GetBlockStatus(&pair, CVM_NVM_BLOCK) == NVM_REQ_INTEGRITY_FAILED);
    assert(Nvm_GetBlockStatus(&pair, CVM_NVM_BLOCK + 1U) == NVM_REQ_OK);
    const size_t first = offset_of(block_info.phyAddr, BUFFER_BYTES);
    const size_t second = offset_of(backup_info.phyAddr, BUFFER_BYTES);
    assert(first != second);
    assert(memcmp(ram, defaults, sizeof b) == 0);
    assert(memcmp(backup_ram, b, sizeof b) == 0);
    assert(memcmp(media + first, b, sizeof b) == 0);
    assert(memcmp(media + second, b, sizeof b) == 0);
    assert(media[second + sizeof b] == crc8(b, sizeof b));
}

static unsigned fee_notifications;
static Fee_NotificationType last_notification;

static void observe_fee(Fee_NotificationType notification)
{
    ++fee_notifications;
    last_notification = notification;
}

/** @brief FEE notifies once per physical job, not once for an entire NVM write/readback pair. */
static void test_fee_notifications(void)
{
    uint8_t value[CVM_NVM_SIZE];
    uint8_t record[BUFFER_BYTES] = {0};
    memcpy(value, payload, sizeof value);
    start();
    write_payload(value);
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);

    fail_program_at = offset_of(fee_runtime.activeSector->info->remAddr, sizeof record);
    assert(Fee_Write(&fee, CVM_NVM_BLOCK, record, observe_fee) == FEE_RETURN_OK);
    assert(Fee_GetJobResult(&fee) == FEE_JOB_RESULT_PENDING && fee_notifications == 0U);
    run_jobs();
    assert(Fee_GetJobResult(&fee) == FEE_JOB_RESULT_NOT_OK);
    assert(fee_notifications == 1U && last_notification == FEE_JOBERRORNOTIFICATION);

    unreadable_record = true;
    assert(Fee_Read(&fee, CVM_NVM_BLOCK, 0, record, observe_fee) == FEE_RETURN_OK);
    run_jobs();
    assert(Fee_GetJobResult(&fee) == FEE_JOB_RESULT_BL_INCONSISTENT);
    assert(fee_notifications == 2U && last_notification == FEE_JOBERRORNOTIFICATION);

    unreadable_record = false;
    assert(Fee_Read(&fee, CVM_NVM_BLOCK, 0, record, observe_fee) == FEE_RETURN_OK);
    run_jobs();
    assert(Fee_GetJobResult(&fee) == FEE_JOB_RESULT_OK);
    assert(fee_notifications == 3U && last_notification == FEE_JOBENDNOTIFICATION);
    assert(memcmp(record, value, sizeof value) == 0);
}

int main(int argc, char **argv)
{
    if (argc == 4 && strcmp(argv[1], "restart") == 0) {
        restore_media(argv[2], (uint8_t)argv[3][0]);
        return 0;
    }
    if (argc == 4 && strcmp(argv[1], "deferred") == 0) {
        test_deferred(argv[2], argv[3]);
        return 0;
    }
    if (argc == 3) {
        test_immediate_result(argv[1], argv[2]);
        return 0;
    }
    assert(argc == 2);
    if (strcmp(argv[1], "redundant-readback") == 0)
        test_redundant_write();
    else if (strcmp(argv[1], "fee-events") == 0)
        test_fee_notifications();
    else if (strncmp(argv[1], "marker", 6) == 0)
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
