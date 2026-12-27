/**
 * @file fee_v2_move_test.c
 * @brief Compare RAM program commands with independent checkpoint vectors.
 * @details 逐段核对搬运器实际发出的命令。只操作模拟介质。
 * @par Status
 * Experimental, FEE03c-2b.
 * @date 2026-12-27
 */
#include "fee_v2_move.h"
#include <stdio.h>
#include <string.h>
#if defined(FEE_MOVE_EVB)
#include "ulp/sys.h"
#include "shell/cmd.h"
#endif

typedef struct {
    uint8_t zone;
    uint16_t offset;
    uint8_t data[8];
} write_t;

typedef struct {
    uint8_t bytes[3072];
    unsigned count;
    write_t writes[24];
} fixture_t;

#include "move_vectors.h"

typedef enum {
    NORMAL, CANCEL, REJECT, FAILED, UNKNOWN, CORRUPT, IO_ERROR
} fault_t;

static const fixture_t *fixture;
static uint8_t media[3072];
static fee_v2_move_t move;
static fee_v2_ref_t refs[2];
static unsigned calls;
static unsigned writes;
static unsigned point;
static fault_t fault;
static bool mismatch;
static bool injected;

static bool accessible(uint8_t zone, uint16_t off, uint16_t size)
{
    ++calls;
    if (zone >= 3U || size == 0U || (uint32_t)off + size > 1024U) {
        mismatch = true;
        return false;
    }
    if (fault == IO_ERROR && calls == point) {
        injected = true;
        return false;
    }
    return true;
}

static bool read_image(void *ctx, uint8_t zone, uint16_t off, uint8_t *dst, uint16_t size)
{
    (void)ctx;
    if (!accessible(zone, off, size)) {
        return false;
    }
    memcpy(dst, media + zone * 1024U + off, size);
    return true;
}

static fee_v2_probe_t probe_image(void *ctx, uint8_t zone, uint16_t off, uint16_t size)
{
    (void)ctx;
    if (!accessible(zone, off, size)) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    for (unsigned i = 0; i < size; ++i) {
        if (media[zone * 1024U + off + i] != 0xffU) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    return FEE_V2_PROBE_BLANK;
}

static fee_v2_program_result_t program_image(void *ctx, uint8_t zone, uint16_t off,
    const uint8_t bytes[8])
{
    (void)ctx;
    ++calls;
    if (writes >= fixture->count || injected) {
        mismatch = true;
        return FEE_V2_PROGRAM_REJECTED;
    }
    const write_t *expected = &fixture->writes[writes];
    if (zone != expected->zone || off != expected->offset || memcmp(bytes, expected->data, 8U) != 0) {
        mismatch = true;
        return FEE_V2_PROGRAM_REJECTED;
    }
    ++writes;
    uint8_t *dst = media + zone * 1024U + off;
    if (fault == IO_ERROR && calls == point) {
        injected = true;
        return FEE_V2_PROGRAM_UNKNOWN;
    }
    if (writes == point && fault >= REJECT && fault <= CORRUPT) {
        injected = true;
        if (fault == REJECT) {
            return FEE_V2_PROGRAM_REJECTED;
        }
        if (fault == FAILED) {
            memcpy(dst, bytes, 4U);
            return FEE_V2_PROGRAM_FAILED;
        }
        memcpy(dst, bytes, 8U);
        if (fault == UNKNOWN) {
            return FEE_V2_PROGRAM_UNKNOWN;
        }
        dst[0] ^= 1U;
        return FEE_V2_PROGRAM_OK;
    }
    memcpy(dst, bytes, 8U);
    return FEE_V2_PROGRAM_OK;
}

static bool run(unsigned index, fault_t mode, unsigned cut, fee_v2_move_status_t expected)
{
    static const fee_v2_key_t keys[] = {{16, 17}, {17, 8}};
    static const fee_v2_config_t cfg = {0x10203040U, {0, 1024, 2048}, 1024, 2, keys};
    static const fee_v2_append_io_t io = {{NULL, read_image, probe_image}, program_image};
    fixture = &fixtures[index];
    memcpy(media, fixture->bytes, sizeof(media));
    fault = mode;
    point = cut;
    calls = 0U;
    writes = 0U;
    mismatch = false;
    injected = false;
    if (!fee_v2_move_begin(&move, &cfg, &io, refs, 2U)) {
        return false;
    }
    if (fee_v2_move_begin(&move, &cfg, &io, refs, 2U)) {
        return false;
    }
    fee_v2_move_status_t status = FEE_V2_MOVE_BUSY;
    for (unsigned step = 0; step < 8192U && status == FEE_V2_MOVE_BUSY; ++step) {
        unsigned before = calls;
        if (mode == CANCEL && writes == cut && !injected) {
            injected = fee_v2_move_cancel(&move);
        }
        status = fee_v2_move_step(&move);
        if (calls > before + 1U) {
            return false;
        }
    }
    unsigned before = calls;
    if (fee_v2_move_step(&move) != status || calls != before || fee_v2_move_cancel(&move)) {
        return false;
    }
    if (mismatch || (mode != NORMAL && !injected)) {
        return false;
    }
    if (mode == IO_ERROR) {
        if (status == FEE_V2_MOVE_BUSY || status == FEE_V2_MOVE_RETIRE_PENDING) {
            return false;
        }
    } else if (status != expected) {
        printf("move %u fault %u cut %u got %u expected %u\n", index, mode, cut, status, expected);
        return false;
    }
    if (status == FEE_V2_MOVE_RETIRE_PENDING) {
        return writes == fixture->count && move.mount.current == fixture->writes[0].zone;
    }
    for (unsigned i = 0; i < 2U; ++i) {
        if (refs[i].slot_offset != FEE_V2_ABSENT_OFFSET || refs[i].data_offset != FEE_V2_ABSENT_OFFSET) {
            return false;
        }
    }
    return true;
}

static int test_move(void)
{
    unsigned count = sizeof(fixtures) / sizeof(fixtures[0]);
    for (unsigned i = 0; i < count; ++i) {
        fee_v2_move_status_t expected = FEE_V2_MOVE_RETIRE_PENDING;
        if (fixtures[i].count == 0U) {
            expected = FEE_V2_MOVE_REJECTED;
        }
        if (!run(i, NORMAL, 0U, expected)) {
            printf("fixture %u failed\n", i);
            return 1;
        }
    }
    unsigned last = fixtures[0].count;
    for (unsigned i = 0; i <= last; ++i) {
        fee_v2_move_status_t expected = FEE_V2_MOVE_CANCELLED;
        if (i >= last - 1U) {
            expected = FEE_V2_MOVE_UNKNOWN;
        }
        if (!run(0, CANCEL, i, expected)) {
            return 1;
        }
    }
    for (unsigned i = 1; i <= last; ++i) {
        for (fault_t mode = REJECT; mode <= CORRUPT; ++mode) {
            fee_v2_move_status_t expected = FEE_V2_MOVE_FAILED;
            if (mode == UNKNOWN || i >= last - 1U) {
                expected = FEE_V2_MOVE_UNKNOWN;
            }
            if (mode == REJECT && i == 1U) {
                expected = FEE_V2_MOVE_REJECTED;
            }
            if (mode == REJECT && i == last - 1U) {
                expected = FEE_V2_MOVE_FAILED;
            }
            if (!run(0, mode, i, expected)) {
                return 1;
            }
        }
    }
#if !defined(FEE_MOVE_EVB)
    if (!run(0, NORMAL, 0U, FEE_V2_MOVE_RETIRE_PENDING)) {
        return 1;
    }
    unsigned total = calls;
    for (unsigned i = 1; i <= total; ++i) {
        if (!run(0, IO_ERROR, i, FEE_V2_MOVE_FAILED)) {
            printf("IO fault %u failed\n", i);
            return 1;
        }
    }
    printf("move IO cuts=%u\n", total);
#endif
    printf("MOVE PASS fixtures=%u cancel=%u faults=%u job=%u\n",
        count, last + 1U, last * 4U, (unsigned)sizeof(move));
    return 0;
}

#if defined(FEE_MOVE_EVB)
static int cmd_move(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return test_move();
}
DECLARE_CMD(move_test) = {"FEEMOVE", cmd_move, "RAM migration"};
#else
int main(void)
{
    return test_move();
}
#endif
