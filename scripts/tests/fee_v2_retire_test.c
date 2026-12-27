/**
 * @file fee_v2_retire_test.c
 * @brief Compare three complete rotations and inject faults into RAM only.
 * @par Status
 * Experimental, FEE03c-2c.
 * @author OpenAI Codex
 * @date 2026-12-27
 */
#include "fee_v2_move.h"
#include "fee_v2_retire.h"
#include <stdio.h>
#include <string.h>
#include "retire_vectors.h"
#if defined(FEE_RETIRE_EVB)
#include "ulp/sys.h"
#include "shell/cmd.h"
#endif

typedef enum {
    NORMAL, IMMEDIATE, START_REJECT, START_UNKNOWN, POLL_REJECT, TIMEOUT,
    HALF_FAILED, HALF_DONE, LATE, DIRTY_FF, DAMAGED_PARENT, NO_ERASE
} fault_t;

static const fee_v2_key_t keys[] = {{16, 17}, {17, 8}};
static const fee_v2_config_t cfg = {0x10203040U, {0, 1024, 2048}, 1024, 2, keys};
static uint8_t media[3072];
static fee_v2_ref_t refs[2];
static fee_v2_retire_t job;
static fee_v2_header_t request;
static unsigned calls;
static unsigned starts;
static unsigned polls;
static unsigned fail_at;
static unsigned target;
static unsigned launch_step;
static fault_t fault;
static bool invalid;
static bool uncertain;

static bool accessible(uint8_t zone, uint16_t off, uint16_t size)
{
    ++calls;
    if (uncertain || zone >= 3U || size == 0U || (unsigned)off + size > 1024U) {
        invalid = true;
        return false;
    }
    return calls != fail_at;
}

static bool read_image(void *context, uint8_t zone, uint16_t off, uint8_t *out, uint16_t size)
{
    (void)context;
    if (!accessible(zone, off, size)) {
        return false;
    }
    memcpy(out, media + 1024U * zone + off, size);
    return true;
}

static fee_v2_probe_t probe_image(void *context, uint8_t zone, uint16_t off, uint16_t size)
{
    (void)context;
    if (!accessible(zone, off, size)) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    if (starts != 0U && fault == DIRTY_FF && zone == target) {
        return FEE_V2_PROBE_OCCUPIED;
    }
    for (unsigned i = 0; i < size; ++i) {
        if (media[1024U * zone + off + i] != 0xffU) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    return FEE_V2_PROBE_BLANK;
}

static fee_v2_program_result_t program_image(void *ctx, uint8_t zone, uint16_t off,
    const uint8_t bytes[8])
{
    if (probe_image(ctx, zone, off, 8U) != FEE_V2_PROBE_BLANK) {
        return FEE_V2_PROGRAM_REJECTED;
    }
    memcpy(media + 1024U * zone + off, bytes, 8U);
    return FEE_V2_PROGRAM_OK;
}

static fee_v2_erase_result_t start(void *ctx, uint32_t offset)
{
    (void)ctx;
    ++calls;
    ++starts;
    if (starts != 1U || offset != target * 1024U || offset >= sizeof(media)) {
        invalid = true;
        return FEE_V2_ERASE_REJECTED;
    }
    if (fault == START_REJECT) {
        return FEE_V2_ERASE_REJECTED;
    }
    if (fault == START_UNKNOWN || calls == fail_at) {
        uncertain = true;
        return FEE_V2_ERASE_UNKNOWN;
    }
    if (fault == IMMEDIATE) {
        memset(media + offset, 0xff, 1024U);
        return FEE_V2_ERASE_DONE;
    }
    return FEE_V2_ERASE_PENDING;
}

static fee_v2_erase_result_t poll(void *ctx)
{
    (void)ctx;
    ++calls;
    ++polls;
    if (uncertain || starts != 1U) {
        invalid = true;
    }
    if (calls == fail_at || fault == POLL_REJECT) {
        uncertain = true;
        return FEE_V2_ERASE_REJECTED;
    }
    if (polls == 1U || fault == TIMEOUT) {
        return FEE_V2_ERASE_PENDING;
    }
    uint8_t *page = media + target * 1024U;
    if (fault == HALF_FAILED || fault == HALF_DONE) {
        memset(page, 0xff, 512U);
        if (fault == HALF_FAILED) {
            return FEE_V2_ERASE_FAILED;
        }
    } else if (fault != NO_ERASE) {
        memset(page, 0xff, 1024U);
    }
    if (fault == LATE) {
        uncertain = true;
        return FEE_V2_ERASE_UNKNOWN;
    }
    if (fault == DAMAGED_PARENT) {
        media[1024] ^= 1U;
    }
    return FEE_V2_ERASE_DONE;
}

static const fee_v2_retire_io_t io = {{NULL, read_image, probe_image}, start, poll, 4U};
static const fee_v2_append_io_t writer = {{NULL, read_image, probe_image}, program_image};

static bool retire(fault_t mode, unsigned cancel_at, unsigned failure, fee_v2_retire_status_t expected)
{
    calls = 0U;
    starts = 0U;
    polls = 0U;
    invalid = false;
    uncertain = false;
    fault = mode;
    fail_at = failure;
    if (!fee_v2_retire_begin(&job, &cfg, &io, refs, 2U, &request)) {
        return false;
    }
    if (fee_v2_retire_begin(&job, &cfg, &io, refs, 2U, &request)) {
        return false;
    }
    fee_v2_retire_status_t status = FEE_V2_RETIRE_BUSY;
    /* 发令时间固定在回绕前一毫秒，第一次轮询跨过回绕点。 */
    uint32_t now = UINT32_MAX;
    for (unsigned step = 1; step < 8192U && status == FEE_V2_RETIRE_BUSY; ++step) {
        if (step == cancel_at && !fee_v2_retire_cancel(&job)) {
            return false;
        }
        unsigned before = calls;
        status = fee_v2_retire_step(&job, now);
        if (calls > before + 1U || invalid) {
            return false;
        }
        if (starts != 0U) {
            if (now == UINT32_MAX) {
                launch_step = step;
            }
            ++now;
            if (fee_v2_retire_cancel(&job)) {
                return false;
            }
        }
    }
    unsigned before = calls;
    if (status == FEE_V2_RETIRE_BUSY || fee_v2_retire_step(&job, now) != status || calls != before) {
        return false;
    }
    if (failure == 0U && status != expected) {
        printf("fault=%u status=%u expected=%u\n", mode, status, expected);
        return false;
    }
    if (failure != 0U && calls < failure) {
        return false;
    }
    if (mode == TIMEOUT && polls != 3U) {
        return false;
    }
    if (status == FEE_V2_RETIRE_CURRENT) {
        return failure == 0U && starts == 1U && job.mount.state == FEE_V2_MOUNT_CURRENT;
    }
    for (unsigned i = 0; i < 2U; ++i) {
        if (refs[i].slot_offset != FEE_V2_ABSENT_OFFSET || refs[i].data_offset != FEE_V2_ABSENT_OFFSET) {
            return false;
        }
    }
    return true;
}

static bool rotate(void)
{
    static fee_v2_move_t move;
    static fee_v2_append_job_t append;
    static fee_v2_append_result_t result;
    uint8_t value[8] = {'c', 'y', 'c', 'l', 'e', '0', '0', '1'};
    uncertain = false;
    fail_at = 0U;
    fault = NORMAL;
    memcpy(media, images[0], sizeof(media));
    for (unsigned round = 0; round < 3U; ++round) {
        unsigned base = round * 3U;
        target = round;
        if (!fee_v2_move_begin(&move, &cfg, &writer, refs, 2U)) {
            return false;
        }
        for (unsigned i = 0; i < 8192U && move.status == FEE_V2_MOVE_BUSY; ++i) {
            fee_v2_move_step(&move);
        }
        if (move.status != FEE_V2_MOVE_RETIRE_PENDING || memcmp(media, images[base + 1U], sizeof(media))) {
            return false;
        }
        request = move.header;
        if (!retire(NORMAL, 0, 0, FEE_V2_RETIRE_CURRENT) || memcmp(media, images[base + 2U], sizeof(media))) {
            return false;
        }
        if (!fee_v2_append_begin(&append, &cfg, &writer, refs, 2U, 17U, value, 8U, &result)) {
            return false;
        }
        for (unsigned i = 0; i < 8192U && append.status == FEE_V2_APPEND_BUSY; ++i) {
            fee_v2_append_step(&append);
        }
        if (append.status != FEE_V2_APPEND_SUCCESS || memcmp(media, images[base + 3U], sizeof(media))) {
            return false;
        }
        ++value[7];
    }
    return true;
}

static bool faults(void)
{
    static const fee_v2_retire_status_t expected[] = {
        FEE_V2_RETIRE_CURRENT, FEE_V2_RETIRE_CURRENT, FEE_V2_RETIRE_REJECTED,
        FEE_V2_RETIRE_UNKNOWN, FEE_V2_RETIRE_UNKNOWN, FEE_V2_RETIRE_UNKNOWN,
        FEE_V2_RETIRE_FAILED, FEE_V2_RETIRE_FAILED, FEE_V2_RETIRE_UNKNOWN,
        FEE_V2_RETIRE_FAILED, FEE_V2_RETIRE_FAILED, FEE_V2_RETIRE_FAILED
    };
    target = 0U;
    /* 第三轮的请求不能用于第一轮，即使介质仍有三代。 */
    memcpy(media, images[1], sizeof(media));
    if (!retire(NORMAL, 0, 0, FEE_V2_RETIRE_REJECTED) || starts != 0U) {
        return false;
    }
    if (fee_v2_decode_header(&cfg, 2U, media + 2048, &request) != FEE_V2_HEADER_SEALED) {
        return false;
    }
    fee_v2_header_t saved = request;
    request.identity.retire = 1U;
    if (!retire(NORMAL, 0, 0, FEE_V2_RETIRE_REJECTED) || starts != 0U) {
        return false;
    }
    request = saved;
    ++request.identity.retire_generation;
    if (!retire(NORMAL, 0, 0, FEE_V2_RETIRE_REJECTED) || starts != 0U) {
        return false;
    }
    request = saved;
    request.checkpoint_digest ^= 1U;
    if (!retire(NORMAL, 0, 0, FEE_V2_RETIRE_REJECTED) || starts != 0U) {
        return false;
    }
    request = saved;
    fee_v2_config_t multi = cfg;
    multi.zone_bytes = 2048U;
    if (fee_v2_retire_begin(&job, &multi, &io, refs, 2U, &request)) {
        return false;
    }
    media[1024 + 64] ^= 1U;
    if (!retire(NORMAL, 0, 0, FEE_V2_RETIRE_REJECTED) || starts != 0U) {
        return false;
    }
    for (fault_t mode = NORMAL; mode <= NO_ERASE; ++mode) {
        memcpy(media, images[1], sizeof(media));
        if (!retire(mode, 0, 0, expected[mode])) {
            return false;
        }
    }
    memcpy(media, images[1], sizeof(media));
    if (!retire(NORMAL, launch_step, 0, FEE_V2_RETIRE_CANCELLED) || starts != 0U) {
        return false;
    }
    /* 目标已被复用，旧请求失效。 */
    memcpy(media, images[4], sizeof(media));
    if (!retire(NORMAL, 0, 0, FEE_V2_RETIRE_REJECTED) || starts != 0U) {
        return false;
    }
    return true;
}

static int test_retire(void)
{
    if (!rotate() || !faults()) {
        printf("retire mismatch\n");
        return 1;
    }
#if !defined(FEE_RETIRE_EVB)
    memcpy(media, images[1], sizeof(media));
    if (!retire(NORMAL, 0, 0, FEE_V2_RETIRE_CURRENT)) {
        return 1;
    }
    unsigned count = calls;
    unsigned boundary = launch_step;
    for (unsigned i = 1; i <= count; ++i) {
        memcpy(media, images[1], sizeof(media));
        if (!retire(NORMAL, 0, i, FEE_V2_RETIRE_FAILED)) {
            printf("IO mismatch %u\n", i);
            return 1;
        }
    }
    memcpy(media, images[1], sizeof(media));
    for (unsigned i = 1; i <= boundary; ++i) {
        if (!retire(NORMAL, i, 0, FEE_V2_RETIRE_CANCELLED) || starts != 0U) {
            return 1;
        }
    }
    printf("retire IO=%u cancel=%u\n", count, boundary);
#endif
    printf("RETIRE PASS rotations=3 modes=12 job=%u\n", (unsigned)sizeof(job));
    return 0;
}

#if defined(FEE_RETIRE_EVB)
static int cmd_retire(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return test_retire();
}
DECLARE_CMD(retire_test) = {"FEERET", cmd_retire, "RAM retirement"};
#else
int main(void)
{
    return test_retire();
}
#endif
