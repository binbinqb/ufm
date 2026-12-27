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
#include "nvm_cvm0146.c" /* Inspect the private RAM mirror. */
#include "nvm_fee_v1.c" /* Inject faults at the physical record address. */

#include "nvm_contract.h"

static uint8_t media[FEE_END - FEE_BASE];
static size_t fail_program_at = sizeof media;
static size_t failed_header_bytes;
static unsigned erase_calls;
static bool fail_gap_check;
static unsigned gap_check_errors;
static const void *stale_record;
static unsigned stale_reads;
static unsigned program_failures;
static unsigned program_calls;
static bool damage_readback;
static bool unreadable_record;
static unsigned unreadable_records;
static unsigned record_reads;
static bool unreadable_primary;
static bool unreadable_headers;
static bool unreadable_peer;
static bool fail_sector_probe;
static unsigned observed_reads;
static bool blank_read_of_programmed_slot;
static uintptr_t fail_slot_probe; /**< One fixed V1 index cannot be classified. */
static uintptr_t fail_slot_read;  /**< Probe says programmed; bytes cannot be read. */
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
    ++observed_reads;
    size_t offset = offset_of(address, bytes);
    if ((uintptr_t)address == fail_slot_probe && bytes == FEE_BLOCK_HEAD_INFO_SIZE) {
        return -1;
    }
    if (fail_sector_probe && bytes == FLASH_PAGE_SZ) {
        return -1;
    }
    if (fail_gap_check && address == (void *)(FEE_BASE + 88U) && bytes > FEE_SECTOR_HEAD_SIZE) {
        ++gap_check_errors;
        return -1;
    }
    for (size_t i = 0; i < bytes; ++i) {
        if (media[offset + i] != 0xffU)
            return 0;
    }
    return 1;
}

int flash_Erase(const void *address, size_t pages)
{
    ++erase_calls;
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
        if (failed_header_bytes != 0U) {
            assert(bytes == FEE_BLOCK_HEAD_INFO_SIZE && failed_header_bytes <= bytes);
            memcpy(media + offset, data, failed_header_bytes);
        }
        return -1;
    }
    if (flash_is_blank(address, bytes) != 1)
        return -1;

    memcpy(media + offset, data, bytes);
    return (int)bytes;
}

int flash_Read(void *data, const void *address, size_t bytes)
{
    ++observed_reads;
    if (blank_read_of_programmed_slot && (uintptr_t)address == FEE_BASE + 928U &&
        bytes == FEE_BLOCK_HEAD_INFO_SIZE) {
        memset(data, 0xff, bytes);
        return (int)bytes;
    }
    if ((uintptr_t)address == fail_slot_read && bytes == FEE_BLOCK_HEAD_INFO_SIZE) {
        return -1;
    }
    if (bytes == FEE_SECTOR_HEAD_SIZE) {
        if (unreadable_headers || (unreadable_peer && (uintptr_t)address >= FEE_BASE + FLASH_PAGE_SZ)) {
            return -1;
        }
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
    if (stale_record != NULL && address == block_info.phyAddr && bytes == BUFFER_BYTES) {
        ++stale_reads;
        address = stale_record;
    }
    memcpy(data, media + offset_of(address, bytes), bytes);
    if (damage_readback && address == block_info.phyAddr && bytes == BUFFER_BYTES) {
        ((uint8_t *)data)[CVM_NVM_SIZE] ^= 1U;
        ++damaged_reads;
    }
    return (int)bytes;
}

/* Checked Host back end: real production signatures, retained byte image, injected I/O. */
static void check_region(const flash_region_t *region)
{
    assert(region && region->start == FEE_BASE && region->bytes == sizeof media);
}

flash_result_t flash_probe(const flash_region_t *region, uintptr_t addr, size_t bytes, flash_blank_t *out)
{
    check_region(region);
    assert(out && addr % 8U == 0U && bytes > 0U && bytes % 8U == 0U);
    const int result = flash_is_blank((void *)addr, bytes);
    if (result < 0) {
        return FLASH_IO;
    }
    *out = FLASH_NONBLANK;
    if (result == 1) {
        *out = FLASH_BLANK;
    }
    return FLASH_OK;
}

flash_result_t flash_program(const flash_region_t *region, uintptr_t addr, const void *src, size_t bytes)
{
    flash_blank_t state;
    const flash_result_t probed = flash_probe(region, addr, bytes, &state);
    if (probed != FLASH_OK) {
        return probed;
    }
    if (state != FLASH_BLANK) {
        return FLASH_NOT_ERASED;
    }
    if (flash_Write((void *)addr, src, bytes) != (int)bytes) {
        return FLASH_IO;
    }
    return FLASH_OK;
}

flash_result_t flash_read_checked(const flash_region_t *region, uintptr_t addr, void *dst, size_t bytes)
{
    check_region(region);
    if (flash_Read(dst, (void *)addr, bytes) != (int)bytes) {
        return FLASH_IO;
    }
    return FLASH_OK;
}

flash_result_t flash_erase_sector(const flash_region_t *region, uintptr_t addr)
{
    check_region(region);
    assert(addr % FLASH_PAGE_SZ == 0U);
    if (flash_Erase((void *)addr, 1U) != 0) {
        return FLASH_IO;
    }
    return FLASH_OK;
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
    const size_t offset = offset_of(block_info.phyAddr, CVM_NVM_RECORD_BYTES);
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
    assert(Nvm_Block_LoadRecord(&plain_table, &nvm_backend_ops, 0, 0, record));
    assert(memcmp(ram, record, sizeof record) == 0);
}

/** @brief Store only simulated flash; a new process must reconstruct its own RAM and index. */
static void save_media(const char *path)
{
    FILE *file = fopen(path, "wb");
    assert(file != NULL && fwrite(media, 1, sizeof media, file) == sizeof media);
    assert(fclose(file) == 0);
}

static void load_media(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file != NULL && fread(media, 1, sizeof media, file) == sizeof media);
    assert(fgetc(file) == EOF && fclose(file) == 0);
}

/** @brief Rebuild indexes from a saved medium with fresh globals; never format it. */
static void restore_media(const char *path, uint8_t expected)
{
    uint8_t expected_value[CVM_NVM_SIZE];
    load_media(path);
    assert(block_info.phyAddr == NULL); /* Fresh process, not the live RAM index. */
    cvm_nvm_init();
    run_jobs();
    assert(erase_calls == 0U && program_calls == 0U);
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

    /* Retry transient failures; a genuinely dirty index gap remains read-only. */
    fail_program_at = sizeof media;
    damage_readback = false;
    unreadable_record = false;
    jobs.accept = true;
    if (force_recovery || strcmp(mode, "write-index") == 0) {
        cvm_nvm_init(); /* Recover the unavailable FEE before any subsequent user request. */
        run_jobs();
    }
    write_payload(c);
    if (strcmp(mode, "write-index") == 0) {
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
        assert(queue.index == 0U && memcmp(ram, a, sizeof a) == 0);
        return;
    }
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
    const NvmType deferred = {&deferred_table, states, &nvm_backend_ops, &runtime};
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
static const Fee_BlockConfigType backup_config = {CVM_NVM_BLOCK + 1U, CVM_NVM_RECORD_BYTES};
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
    const Nvm_MethodType pair_ops = {pair_write, pair_read, cvm_nvm_crc8, result, status};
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
    assert(media[second + sizeof b] == cvm_nvm_crc8(b, sizeof b));

    unreadable_record = false;
    assert(Nvm_Erase(&pair, CVM_NVM_BLOCK) == NVM_RETURN_OK);
    drain_pair(&pair);
    assert(Nvm_GetBlockStatus(&pair, CVM_NVM_BLOCK) == NVM_REQ_OK);
    assert(Nvm_GetBlockStatus(&pair, CVM_NVM_BLOCK + 1U) == NVM_REQ_OK);
    assert(memcmp(media + offset_of(block_info.phyAddr, BUFFER_BYTES), defaults, sizeof b) == 0);
    assert(memcmp(media + offset_of(backup_info.phyAddr, BUFFER_BYTES), defaults, sizeof b) == 0);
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

/** @brief Advance only the real two-block FEE; this fixture has no NVM dataset mapping. */
static void step_pair_fee(void)
{
    for (unsigned step = 0; step < 160U; ++step) {
        Fee_MainFunction(&pair_fee);
    }
    assert(Fee_GetStatus(&pair_fee) == FEE_STATUS_IDLE);
}

static void pair_value(uint16_t id, uint8_t byte, bool write)
{
    uint8_t value[BUFFER_BYTES];
    uint8_t expected[BUFFER_BYTES];
    memset(expected, byte, sizeof expected);
    if (write) {
        memcpy(value, expected, sizeof value);
        assert(Fee_Write(&pair_fee, id, value, NULL) == FEE_RETURN_OK);
    } else {
        memset(value, 0, sizeof value);
        assert(Fee_Read(&pair_fee, id, 0, value, NULL) == FEE_RETURN_OK);
    }
    step_pair_fee();
    assert(Fee_GetJobResult(&pair_fee) == FEE_JOB_RESULT_OK);
    assert(memcmp(value, expected, sizeof value) == 0);
}

static void test_interleaved(const char *mode, const char *image)
{
    const uint16_t first = CVM_NVM_BLOCK;
    const uint16_t second = backup_config.number;
    if (strcmp(mode, "pair-restart") == 0) {
        load_media(image);
        Fee_Configure(&pair_fee);
        step_pair_fee();
        pair_value(first, 'A', false);
        pair_value(second, 'X', false);
        return;
    }

    memset(media, 0xff, sizeof media);
    Fee_Configure(&pair_fee);
    step_pair_fee();
    pair_value(first, 'A', true);
    pair_value(second, 'X', true);

    uint8_t value[BUFFER_BYTES];
    memset(value, 'B', sizeof value);
    fail_program_at = offset_of(info[0].headInfoAddr, FEE_BLOCK_HEAD_INFO_SIZE);
    assert(Fee_Write(&pair_fee, first, value, NULL) == FEE_RETURN_OK);
    step_pair_fee();
    assert(Fee_GetJobResult(&pair_fee) == FEE_JOB_RESULT_NOT_OK && program_failures == 1U);
    fail_program_at = sizeof media;
    const unsigned before = program_calls;
    assert(Fee_Write(&pair_fee, second, value, NULL) == FEE_RETURN_NOT_OK);
    pair_value(second, 'X', false);
    pair_value(first, 'A', false);
    assert(before == program_calls && !Fee_QuerySysJobIsLock(&jobs));
    save_media(image);
}

/** @brief Save separate B and C media images across an index commit fault. */
static void test_index_chain(const char *mode, const char *after_b, const char *after_c)
{
    uint8_t value[CVM_NVM_SIZE];
    const bool normal = strcmp(mode, "index-ok") == 0;
    const bool tail = strcmp(mode, "index-tail") == 0;
    start();
    memset(value, 'A', sizeof value);
    write_payload(value);
    if (tail) {
        /* Leave room for B but not two more records before GC. */
        const size_t slot = BUFFER_BYTES + FEE_BLOCK_HEAD_INFO_SIZE;
        while ((size_t)(info[0].headInfoAddr - info[0].remAddr) > 2U * slot + Fee_BLOCK_WRITE_ALIGNED_SIZE) {
            write_payload(value);
            assert(info[0].status == FEE_SECTOR_ACTIVE);
        }
        assert(Fee_CheckRemSpace(&sectors[0], &block));
    }
    assert(memcmp(ram, value, sizeof value) == 0);
    const size_t header = offset_of(info[0].headInfoAddr, FEE_BLOCK_HEAD_INFO_SIZE);
    const size_t body = offset_of(info[0].remAddr, BUFFER_BYTES);
    if (!normal) {
        fail_program_at = header;
        if (strcmp(mode, "index-torn") == 0) {
            failed_header_bytes = 1U;
        } else if (strcmp(mode, "index-late") == 0) {
            failed_header_bytes = FEE_BLOCK_HEAD_INFO_SIZE;
        }
    }
    memset(value, 'B', sizeof value);
    if (strcmp(mode, "index-sparse") == 0) {
        memset(value, 0xff, Fee_BLOCK_WRITE_ALIGNED_SIZE);
    }
    write_payload(value);
    assert(memcmp(media + body, value, sizeof value) == 0);
    if (normal) {
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
    } else {
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
        assert(program_failures == 1U);
        if (failed_header_bytes == 1U) {
            assert(media[header] != 0xffU && media[header + 1U] == 0xffU);
        } else if (failed_header_bytes == FEE_BLOCK_HEAD_INFO_SIZE) {
            assert(memcmp(media + header, cache, FEE_BLOCK_HEAD_INFO_SIZE) == 0);
        } else {
            assert(flash_is_blank((void *)(FEE_BASE + header), FEE_BLOCK_HEAD_INFO_SIZE));
        }
    }
    save_media(after_b);

    fail_program_at = sizeof media;
    const unsigned attempts = program_calls;
    memset(value, 'C', sizeof value);
    write_payload(value);
    save_media(after_c);
    const Nvm_BlockState result_c = Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK);
    printf("%s: after C result=%u mirror=%c programs=%u\n", mode, (unsigned)result_c, ram[0], program_calls - attempts);
    fflush(stdout);
    if (normal) {
        assert(result_c == NVM_REQ_OK && memcmp(ram, value, sizeof value) == 0);
    } else {
        assert(result_c == NVM_REQ_NOT_OK);
        assert(program_calls == attempts && ram[0] == 'A');
        assert(queue.index == 0U && Nvm_GetStatus(&cvm_nvm) == NVM_STATE_IDLE);
    }
}

/** @brief A CRC-valid older payload is not proof that the just-requested B was read back. */
static void test_stale_readback(const char *image)
{
    uint8_t value[CVM_NVM_SIZE];
    start();
    memset(value, 'A', sizeof value);
    write_payload(value);
    stale_record = block_info.phyAddr;
    memset(value, 'B', sizeof value);
    write_payload(value);
    save_media(image);
    assert(stale_reads == 1U);
    assert(memcmp(media + offset_of(block_info.phyAddr, BUFFER_BYTES), value, sizeof value) == 0);
    printf("stale readback: result=%u physical=%c mirror=%u\n",
           (unsigned)Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK), value[0], ram[0]);
    fflush(stdout);
    assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_INTEGRITY_FAILED);
}

/** @brief Cold-start a file-backed medium and report the real FEE/NVM result and side effects. */
static void observe_cold_media(const char *fault, const char *input, const char *output)
{
    load_media(input);
    blank_read_of_programmed_slot = strcmp(fault, "read-ff-second") == 0;
    if (strcmp(fault, "probe-first") == 0)
        fail_slot_probe = FEE_BASE + 944U;
    if (strcmp(fault, "probe-second") == 0)
        fail_slot_probe = FEE_BASE + 928U;
    if (strcmp(fault, "read-first") == 0)
        fail_slot_read = FEE_BASE + 944U;
    if (strcmp(fault, "read-second") == 0)
        fail_slot_read = FEE_BASE + 928U;
    unreadable_peer = strcmp(fault, "peer-headers") == 0;
    unreadable_headers = strcmp(fault, "headers") == 0;
    fail_sector_probe = strcmp(fault, "blank-check") == 0;
    cvm_nvm_init();
    run_jobs();
    const int status = Fee_GetStatus(&fee);
    const char *name = "OTHER";
    if (status == FEE_STATUS_IDLE) {
        name = "IDLE";
    } else if (status == FEE_STATUS_ERROR) {
        name = "ERROR";
    }
    const unsigned restore_result = Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK);
    const uint8_t sample = ram[0];
    const unsigned uniform = memcmp(ram, ram + 1, CVM_NVM_SIZE - 1U) == 0;
    const unsigned pending = queue.index;
    uint8_t readback[CVM_NVM_SIZE];
    memset(readback, 0x7e, sizeof readback);
    assert(Nvm_Read(&cvm_nvm, CVM_NVM_BLOCK, readback) == NVM_RETURN_OK);
    run_jobs();
    const unsigned read_result = Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK);
    const unsigned write_gate = jobs.accept && fee_runtime.activeSector &&
        fee_runtime.activeSector->info->headInfoAddr != NULL;
    if (!write_gate) {
        uint8_t value[BUFFER_BYTES] = {0};
        assert(Fee_Write(&fee, CVM_NVM_BLOCK, value, NULL) == FEE_RETURN_NOT_OK);
        assert(!Fee_QuerySysJobIsLock(&jobs));
    }
    uint8_t guard[BUFFER_BYTES];
    memset(guard, 0x5c, sizeof guard);
    const unsigned reads_before = observed_reads;
    assert(Fee_Read(&fee, CVM_NVM_BLOCK, 1U, guard, NULL) == FEE_RETURN_NOT_OK);
    assert(Fee_Read(&fee, CVM_NVM_BLOCK, 0U, NULL, NULL) == FEE_RETURN_NOT_OK);
    run_jobs();
    assert(observed_reads == reads_before);
    for (size_t i = 0; i < sizeof guard; ++i)
        assert(guard[i] == 0x5cU);
    printf("%s %u %u %u %u %u %u %u %u %u %u %u\n", name, (unsigned)jobs.accept,
           erase_calls, program_calls, restore_result, sample, uniform, pending, read_result, readback[0],
           write_gate, (unsigned)queue.index);
    save_media(output);
}

/** @brief Move a real NVM redundant pair or two independent datasets through a normal FEE GC. */
static void test_gc_nvm_pair(const char *mode, const char *operation, const char *image)
{
    const bool redundant = strcmp(mode, "redundant") == 0;
    const bool restore = strcmp(operation, "cold") == 0;
    uint8_t second_ram[BUFFER_BYTES] = {0};
    uint8_t value[CVM_NVM_SIZE];
    Nvm_BlockInfoType pair_state[2] = {0};
    const Nvm_BlockBuffType buffers[] = {{defaults, ram}, {defaults, second_ram}};
    Nvm_BlockItemType descriptor = {
        CVM_NVM_BLOCK, CVM_NVM_SIZE, NVM_BLOCK_DATASET, 2U, true, NVM_CRC8, 1U,
        buffers, pair_state, temp
    };
    if (redundant) {
        descriptor.type = NVM_BLOCK_REDUNDANT;
    }
    const Nvm_BlockType table = {1U, &descriptor};
    const Nvm_MethodType methods = {pair_write, pair_read, cvm_nvm_crc8, result, status};
    const NvmType nvm = {&table, states, &methods, &runtime};

    if (restore) {
        load_media(image);
    } else {
        memset(media, 0xff, sizeof(media));
    }
    Fee_Configure(&pair_fee);
    Nvm_Configure(&nvm);
    drain_pair(&nvm);
    if (!restore) {
        memset(value, 'X', sizeof(value));
        if (!redundant) {
            assert(Nvm_Write(&nvm, CVM_NVM_BLOCK + 1U, value) == NVM_RETURN_OK);
            drain_pair(&nvm);
            assert(Nvm_GetBlockStatus(&nvm, CVM_NVM_BLOCK + 1U) == NVM_REQ_OK);
        }
        const unsigned before = erase_calls;
        /* Repeatedly supersede key 0 without writing through the FEE test API. */
        for (unsigned revision = 0; revision < 60U && erase_calls == before; ++revision) {
            memset(value, 'A' + revision % 12U, sizeof(value));
            assert(Nvm_Write(&nvm, CVM_NVM_BLOCK, value) == NVM_RETURN_OK);
            drain_pair(&nvm);
            assert(Nvm_GetBlockStatus(&nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
        }
        assert(erase_calls == before + 1U);
        memset(value, 'Z', sizeof(value));
        assert(Nvm_Write(&nvm, CVM_NVM_BLOCK, value) == NVM_RETURN_OK);
        drain_pair(&nvm);
        assert(Nvm_GetBlockStatus(&nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
        save_media(image);
    } else {
        assert(Nvm_ReadAll(&nvm) == NVM_RETURN_OK);
        drain_pair(&nvm);
        assert(program_calls == 0U && erase_calls == 0U);
    }

    for (unsigned dataset = 0; dataset < 2U; ++dataset) {
        uint8_t expected = 'Z';
        if (!redundant && dataset == 1U) {
            expected = 'X';
        }
        assert(Nvm_GetBlockStatus(&nvm, CVM_NVM_BLOCK + dataset) == NVM_REQ_OK);
        for (unsigned i = 0; i < CVM_NVM_SIZE; ++i) {
            assert(buffers[dataset].ramBuffPtr[i] == expected);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "contract") == 0) {
        int line = test_nvm_contract();
        printf("NVM contract line=%d\n", line);
        return line;
    }
    if (argc == 5 && strcmp(argv[1], "gc-nvm-pair") == 0) {
        test_gc_nvm_pair(argv[2], argv[3], argv[4]);
        return 0;
    }
    if (argc == 5 && strcmp(argv[1], "cold-observe") == 0) {
        observe_cold_media(argv[2], argv[3], argv[4]);
        return 0;
    }
    if (argc == 4 && strncmp(argv[1], "index-", 6) == 0) {
        test_index_chain(argv[1], argv[2], argv[3]);
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "clean-gc") == 0) {
        uint8_t value[CVM_NVM_SIZE];
        start();
        const unsigned before = erase_calls;
        unsigned i;
        for (i = 0; i < 80U && before == erase_calls; ++i) {
            memset(value, (uint8_t)('A' + i % 26U), sizeof value);
            write_payload(value);
            assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
        }
        assert(erase_calls > before);
        memset(value, 'G', sizeof value);
        write_payload(value);
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
        save_media(argv[2]);
        return 0;
    }
    if (argc == 5 && (strcmp(argv[1], "locked") == 0 || strcmp(argv[1], "probe-error") == 0)) {
        uint8_t before[sizeof media];
        uint8_t value[CVM_NVM_SIZE];
        fail_gap_check = strcmp(argv[1], "probe-error") == 0;
        restore_media(argv[2], (uint8_t)argv[3][0]);
        assert(gap_check_errors == (unsigned)fail_gap_check);
        memcpy(before, media, sizeof before);
        memset(value, 'D', sizeof value);
        write_payload(value);
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_NOT_OK);
        assert(erase_calls == 0U && program_calls == 0U && memcmp(before, media, sizeof before) == 0);
        assert(ram[0] == (uint8_t)argv[3][0] && queue.index == 0U && !Fee_QuerySysJobIsLock(&jobs));
        save_media(argv[4]);
        return 0;
    }
    if (argc == 5 && strcmp(argv[1], "reopen") == 0) {
        uint8_t value[CVM_NVM_SIZE];
        restore_media(argv[2], (uint8_t)argv[3][0]);
        memset(value, 'D', sizeof value);
        uint8_t before[sizeof media];
        memcpy(before, media, sizeof before);
        write_payload(value);
        assert(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
        if (erase_calls == 0U) {
            for (size_t i = 0; i < sizeof media; ++i) {
                if (before[i] != 0xffU) {
                    assert(media[i] == before[i]); /* Includes the unreachable B payload. */
                }
            }
        }
        save_media(argv[4]);
        return 0;
    }
    if (argc == 3 && strncmp(argv[1], "pair-", 5) == 0) {
        test_interleaved(argv[1], argv[2]);
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "stale-record") == 0) {
        test_stale_readback(argv[2]);
        return 0;
    }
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
