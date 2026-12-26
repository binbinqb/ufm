/**
 * @file fee_v2_order.c
 * @brief 在主机和隔离 EVB 用实际 V2 扫描器重放同一批掉电镜像。
 */
#include "fee_v2_append.h"
#include <stdio.h>
#include <string.h>

#if defined(FEE_ORDER_EVB)
#include "ulp/sys.h"
#include "shell/cmd.h"
#endif

typedef enum {
    EXPECT_OLD,
    EXPECT_CLOSED,
    EXPECT_NEW,
    EXPECT_HISTORY
} expected_t;

typedef struct {
    uint16_t offset;
    uint8_t bytes[8];
} patch_t;

typedef struct {
    uint8_t count;
    bool unreadable;
    expected_t expected;
    patch_t patches[6];
} order_case_t;

typedef struct {
    uint8_t value[17];
    uint8_t count;
    patch_t writes[5];
} order_plan_t;

#include "order_vectors.h"

static const fee_v2_key_t keys[] = {{16, 17}, {17, 8}};
static const fee_v2_config_t cfg = {0x10203040U, {0, 1024, 2048}, 1024, 2, keys};
static uint8_t page[1024];
static bool occupied[128];
static bool unreadable;
static fee_v2_job_t job;
static fee_v2_mount_t mount_result;
static fee_v2_ref_t refs[2];

static bool accessible(uint8_t zone, uint16_t off, uint16_t size)
{
    if (zone >= 3U || size == 0U || (uint32_t)off + size > sizeof(page)) {
        return false;
    }
    if (zone == 1U && unreadable) {
        return false;
    }
    return true;
}

static bool read_image(void *context, uint8_t zone, uint16_t off, uint8_t *out, uint16_t size)
{
    (void)context;
    if (!accessible(zone, off, size)) {
        return false;
    }
    const uint8_t *src = initial[zone];
    if (zone == 1U) {
        src = page;
    }
    memcpy(out, src + off, size);
    return true;
}

static fee_v2_probe_t probe_image(void *context, uint8_t zone, uint16_t off, uint16_t size)
{
    (void)context;
    if (!accessible(zone, off, size) || off % 8U != 0U || size % 8U != 0U) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    for (unsigned i = off; i < (unsigned)off + size; ++i) {
        /* 初始镜像跳过全 FF 编程。故障切点还要保留不可见的占用。 */
        if (zone == 1U && occupied[i / 8U]) {
            return FEE_V2_PROBE_OCCUPIED;
        }
        if (initial[zone][i] != 0xffU) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    return FEE_V2_PROBE_BLANK;
}

static unsigned cold_steps;

static bool check_mount(expected_t expected)
{
    static const fee_v2_io_t io = {NULL, read_image, probe_image};
    /* 每次都从零开始，不能使用掉电前的 RAM 索引。 */
    memset(&job, 0, sizeof(job));
    if (!fee_v2_mount_begin(&job, &cfg, &io, refs, 2U, &mount_result)) {
        return false;
    }
    fee_v2_step_t state = FEE_V2_STEP_BUSY;
    for (cold_steps = 0; cold_steps < 4096U && state == FEE_V2_STEP_BUSY; ++cold_steps) {
        state = fee_v2_job_step(&job);
    }
    if (state != FEE_V2_STEP_DONE) {
        return false;
    }
    if (expected == EXPECT_HISTORY) {
        if (mount_result.state != FEE_V2_MOUNT_HISTORICAL_ONLY ||
            mount_result.current != FEE_V2_ABSENT_ZONE) {
            return false;
        }
        for (unsigned i = 0; i < 2U; ++i) {
            if (refs[i].data_offset != FEE_V2_ABSENT_OFFSET ||
                refs[i].slot_offset != FEE_V2_ABSENT_OFFSET) {
                return false;
            }
        }
        return true;
    }
    if (mount_result.state != FEE_V2_MOUNT_CURRENT || mount_result.current != 1U) {
        return false;
    }
    if (mount_result.zones[1].closed_tail != (expected == EXPECT_CLOSED)) {
        return false;
    }
    if (refs[1].data_offset != 88U || refs[1].slot_offset != 928U) {
        return false;
    }
    if (expected == EXPECT_NEW) {
        return refs[0].data_offset == 96U && refs[0].slot_offset == 912U;
    }
    return refs[0].data_offset == 64U && refs[0].slot_offset == 944U;
}

static bool replay(const order_case_t *row)
{
    memcpy(page, initial[1], sizeof(page));
    memset(occupied, 0, sizeof(occupied));
    unreadable = row->unreadable;
    for (unsigned i = 0; i < row->count; ++i) {
        const patch_t *patch = &row->patches[i];
        memcpy(page + patch->offset, patch->bytes, 8U);
        occupied[patch->offset / 8U] = true;
    }

    return check_mount(row->expected);
}

typedef struct {
    unsigned stop;
    fee_v2_program_result_t reply;
    bool cancel;
    fee_v2_append_status_t status;
    expected_t cold;
} fault_t;

static const order_plan_t *plan;
static const fault_t *fault;
static unsigned calls;
static bool mismatch;

static fee_v2_program_result_t program_image(void *ctx, uint8_t zone, uint16_t off,
    const uint8_t bytes[8])
{
    if (zone != 1U || calls >= plan->count || probe_image(ctx, zone, off, 8U) != FEE_V2_PROBE_BLANK) {
        mismatch = true;
        return FEE_V2_PROGRAM_REJECTED;
    }
    const patch_t *write = &plan->writes[calls];
    if (off != write->offset || memcmp(bytes, write->bytes, 8U) != 0) {
        mismatch = true;
        return FEE_V2_PROGRAM_REJECTED;
    }
    ++calls;
    fee_v2_program_result_t reply = FEE_V2_PROGRAM_OK;
    if (calls == fault->stop) {
        reply = fault->reply;
    }
    /* 模拟命令实际写完，但调用方未能确认结果。拒绝则不碰介质。 */
    if (reply != FEE_V2_PROGRAM_REJECTED) {
        memcpy(page + off, bytes, 8U);
        occupied[off / 8U] = true;
    }
    return reply;
}

static bool append_case(const order_plan_t *writes, const fault_t *test)
{
    static const fee_v2_append_io_t io = {{NULL, read_image, probe_image}, program_image};
    static fee_v2_append_job_t append;
    static fee_v2_append_result_t result;
    plan = writes;
    fault = test;
    calls = 0U;
    mismatch = false;
    unreadable = false;
    memcpy(page, initial[1], sizeof(page));
    memset(occupied, 0, sizeof(occupied));
    memset(&append, 0, sizeof(append));
    if (!fee_v2_append_begin(&append, &cfg, &io, refs, 2U, 16U, plan->value, 17U, &result)) {
        return false;
    }
    fee_v2_append_status_t status = FEE_V2_APPEND_BUSY;
    bool cancelled = false;
    for (unsigned step = 0; step < 4096U && status == FEE_V2_APPEND_BUSY; ++step) {
        status = fee_v2_append_step(&append);
        if (fault->cancel && !cancelled && calls == fault->stop) {
            cancelled = fee_v2_append_cancel(&append);
        }
    }
    if (mismatch || status != fault->status || result.status != status || cancelled != fault->cancel) {
        return false;
    }
    if (calls != fault->stop || result.commit_attempted != (calls == plan->count)) {
        return false;
    }
    if (status != FEE_V2_APPEND_SUCCESS) {
        for (unsigned i = 0; i < 2U; ++i) {
            if (refs[i].data_offset != FEE_V2_ABSENT_OFFSET || refs[i].slot_offset != FEE_V2_ABSENT_OFFSET) {
                return false;
            }
        }
    }
    return check_mount(fault->cold);
}

static bool check_append(void)
{
    /* 普通数据共五次编程，第一次写描述符，最后一次写提交字。 */
    static const fault_t faults[] = {
        {1, FEE_V2_PROGRAM_OK, true, FEE_V2_APPEND_CANCELLED, EXPECT_CLOSED},
        {5, FEE_V2_PROGRAM_OK, true, FEE_V2_APPEND_UNKNOWN, EXPECT_NEW},
        {1, FEE_V2_PROGRAM_REJECTED, false, FEE_V2_APPEND_REJECTED, EXPECT_OLD},
        {2, FEE_V2_PROGRAM_REJECTED, false, FEE_V2_APPEND_FAILED, EXPECT_CLOSED},
        {2, FEE_V2_PROGRAM_FAILED, false, FEE_V2_APPEND_FAILED, EXPECT_CLOSED},
        {2, FEE_V2_PROGRAM_UNKNOWN, false, FEE_V2_APPEND_UNKNOWN, EXPECT_CLOSED},
        {5, FEE_V2_PROGRAM_UNKNOWN, false, FEE_V2_APPEND_UNKNOWN, EXPECT_NEW}
    };
    for (unsigned i = 0; i < sizeof(plans) / sizeof(plans[0]); ++i) {
        const fault_t success = {plans[i].count, FEE_V2_PROGRAM_OK, false, FEE_V2_APPEND_SUCCESS, EXPECT_NEW};
        if (!append_case(&plans[i], &success)) {
            return false;
        }
    }
    unsigned closed = 0U;
    unsigned max_steps = 0U;
    for (unsigned i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i) {
        if (!append_case(&plans[0], &faults[i])) {
            return false;
        }
        if (faults[i].cold == EXPECT_CLOSED) {
            ++closed;
        }
        if (cold_steps > max_steps) {
            max_steps = cold_steps;
        }
    }
    printf("FEE faults closed=%u max cold steps=%u\n", closed, max_steps);
    return true;
}

static int run_order_test(void)
{
    unsigned count = sizeof(vectors) / sizeof(vectors[0]);
    for (unsigned i = 0; i < count; ++i) {
        if (!replay(&vectors[i])) {
            printf("FEE order mismatch at %u\n", i);
            return 1;
        }
    }
    if (!check_append()) {
        printf("FEE append mismatch\n");
        return 1;
    }
    printf("FEE order PASS %u\n", count);
    return 0;
}

#if defined(FEE_ORDER_EVB)
static int cmd_fee_order(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return run_order_test();
}
DECLARE_CMD(fee_order_test) = {"FEEORDER", cmd_fee_order, "RAM recovery test"};
#else
int main(void)
{
    return run_order_test();
}
#endif
