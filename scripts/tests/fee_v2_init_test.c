/**
 * @file fee_v2_init_test.c
 * @brief 核对首次建区每一笔写入。主机和板上均只访问 RAM。
 * @date 2026-12-27
 */
#include "fee_v2_init.h"
#include <string.h>
#ifndef FEE_INIT_RAM
#include <stdio.h>
#include <stdlib.h>
#endif

typedef struct {
    uint8_t zone;
    uint16_t offset;
    uint8_t data[8];
} command_t;

#include "init_vectors.h"

static const fee_v2_key_t keys[] = {{1, 3}, {2, 8}, {3, 9}};
static const fee_v2_config_t cfg = {0x10203040U, {0, 1024, 2048}, 1024, 3, keys};
static fee_v2_init_t job;
static fee_v2_ref_t refs[3];
static uint8_t media[3][1024];
static uint8_t used[3][128];
static unsigned calls, cursor, cut, io_error;
static bool mismatch;
typedef enum { NORMAL, CANCEL, REVOKE, REJECT, FAIL, LATE, DAMAGE } fault_t;
static fault_t fault;

static bool accessible(uint8_t zone, uint16_t off, uint16_t len)
{
    ++calls;
    if (zone >= 3U || len == 0U || off + len > 1024) {
        mismatch = true;
        return false;
    }
    return calls != io_error;
}

static bool read_bytes(void *ctx, uint8_t zone, uint16_t off, uint8_t *dst, uint16_t len)
{
    (void)ctx;
    if (!accessible(zone, off, len)) {
        return false;
    }
    memcpy(dst, &media[zone][off], len);
    return true;
}

static fee_v2_probe_t probe(void *ctx, uint8_t zone, uint16_t off, uint16_t len)
{
    (void)ctx;
    if (!accessible(zone, off, len)) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    for (unsigned i = off; i < off + len; ++i) {
        if (used[zone][i / 8U] || media[zone][i] != 255U) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    return FEE_V2_PROBE_BLANK;
}

static fee_v2_program_result_t program(void *ctx, uint8_t zone, uint16_t off, const uint8_t *data)
{
    (void)ctx;
    ++calls;
    if (cursor >= 32U || calls > io_error) {
        mismatch = true;
        return FEE_V2_PROGRAM_REJECTED;
    }
    const command_t *cmd = &expected[cursor];
    if (zone != cmd->zone || off != cmd->offset || memcmp(data, cmd->data, 8U) != 0) {
        mismatch = true;
        return FEE_V2_PROGRAM_REJECTED;
    }
    if (used[zone][off / 8U]) {
        mismatch = true;
        return FEE_V2_PROGRAM_REJECTED;
    }
    ++cursor;
    if (calls == io_error || (cursor == cut && fault == REJECT)) {
        return FEE_V2_PROGRAM_REJECTED;
    }
    if (cursor == cut && fault == LATE) {
        return FEE_V2_PROGRAM_UNKNOWN;
    }
    used[zone][off / 8U] = 1U;
    memcpy(&media[zone][off], data, 8U);
    if (cursor == cut && fault == DAMAGE) {
        media[zone][off] ^= 1U;
    }
    if (cursor == cut && fault == FAIL) {
        return FEE_V2_PROGRAM_FAILED;
    }
    return FEE_V2_PROGRAM_OK;
}

static const fee_v2_append_io_t io = {{NULL, read_bytes, probe}, program};

static bool run(unsigned start, fault_t mode, unsigned point, fee_v2_init_status_t wanted)
{
    calls = 0U;
    mismatch = false;
    cursor = start;
    fault = mode;
    cut = point;
    memset(&job, 0, sizeof(job));
    if (!fee_v2_init_begin(&job, &cfg, &io, refs, 3U) ||
            fee_v2_init_begin(&job, &cfg, &io, refs, 3U)) {
        return false;
    }
    for (unsigned step = 0; step < 3000U; ++step) {
        unsigned before = calls;
        if (mode == CANCEL && cursor == point) {
            if (!fee_v2_init_cancel(&job)) {
                return false;
            }
        }
        bool authorized = !(mode == REVOKE && cursor == point);
        fee_v2_init_status_t result = fee_v2_init_step(&job, authorized);
        if (mismatch || calls > before + 1U) {
            return false;
        }
        if (result != FEE_V2_INIT_BUSY) {
            before = calls;
            if (mode == LATE) {
                /* 超时后才落盘，终态不能因迟到成功而继续发令。 */
                const command_t *cmd = &expected[point - 1U];
                memcpy(&media[cmd->zone][cmd->offset], cmd->data, 8U);
                used[cmd->zone][cmd->offset / 8U] = 1U;
            }
            if (fee_v2_init_step(&job, true) != result || calls != before) {
                return false;
            }
            if (io_error != UINT32_MAX) {
                return result != FEE_V2_INIT_READY;
            }
            return result == wanted && cursor == point;
        }
    }
    return false;
}

static void reset_image(void)
{
    memset(media, 255, sizeof(media));
    memset(used, 0, sizeof(used));
    io_error = UINT32_MAX;
}

#define CHECK(condition) do { if (!(condition)) { return __LINE__; } } while (0)

/** @brief 返回首个失败行号，零表示全部通过。 */
int init_test(void)
{
    reset_image();
    CHECK(run(0, NORMAL, 32, FEE_V2_INIT_READY));
    CHECK(run(32, NORMAL, 32, FEE_V2_INIT_READY));
    for (unsigned i = 0; i <= 32U; ++i) {
        reset_image();
        CHECK(run(0, REVOKE, i, FEE_V2_INIT_DENIED));
        reset_image();
        CHECK(run(0, CANCEL, i, FEE_V2_INIT_CANCELLED));
        if (i == 0U || i == 16U || i == 32U) {
            CHECK(run(i, NORMAL, 32, FEE_V2_INIT_READY));
        } else {
            CHECK(run(i, NORMAL, i, FEE_V2_INIT_UNSAFE));
        }
    }
    for (unsigned i = 1; i <= 32U; ++i) {
        reset_image();
        CHECK(run(0, REJECT, i, FEE_V2_INIT_FAILED));
        reset_image();
        CHECK(run(0, FAIL, i, FEE_V2_INIT_FAILED));
        reset_image();
        CHECK(run(0, DAMAGE, i, FEE_V2_INIT_UNKNOWN));
        reset_image();
        CHECK(run(0, LATE, i, FEE_V2_INIT_UNKNOWN));
    }
    return 0;
}

#ifndef FEE_INIT_RAM
int main(int argc, char **argv)
{
    int line = init_test();
    if (line != 0) {
        printf("failure line=%d cursor=%u state=%d\n", line, cursor, job.status);
        return 1;
    }
    reset_image();
    CHECK(run(0, NORMAL, 32, FEE_V2_INIT_READY));
    unsigned total = calls;
    for (unsigned i = 1; i <= total; ++i) {
        reset_image();
        io_error = i;
        CHECK(run(0, NORMAL, 32, FEE_V2_INIT_FAILED));
    }
    reset_image();
    FILE *file = fopen("cuts.bin", "rb");
    CHECK(file != NULL && argc == 2);
    int count = atoi(argv[1]);
    for (int i = 0; i < count; ++i) {
        int start = fgetc(file);
        CHECK(fread(media, sizeof(media), 1, file) == 1);
        CHECK(fread(used, sizeof(used), 1, file) == 1);
        CHECK(run(0, REVOKE, 0, FEE_V2_INIT_DENIED));
        if (start == 255) {
            CHECK(run(0, NORMAL, 0, FEE_V2_INIT_UNSAFE));
        } else {
            CHECK(run((unsigned)start, NORMAL, 32, FEE_V2_INIT_READY));
        }
    }
    CHECK(fgetc(file) == EOF);
    fclose(file);
    printf("init PASS images=%d io=%u job=%u\n", count, total, (unsigned)sizeof(job));
    return 0;
}
#endif
