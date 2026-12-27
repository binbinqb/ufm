/**
 * @file fee_v2_migration.c
 * @brief 用真实冷启动扫描器重放迁移镜像，所有介质操作均在 RAM 内。
 */
#include "fee_v2_format.h"
#include <stdio.h>
#include <string.h>

#if defined(FEE_MIGRATION_EVB)
#include "ulp/sys.h"
#include "shell/cmd.h"
#endif

typedef struct {
    uint16_t address;
    bool used;
    uint8_t data[8];
} change_t;

typedef struct {
    uint16_t first;
    uint16_t end;
    uint8_t unreadable;
    fee_v2_mount_state_t state;
    uint8_t current;
    uint8_t previous;
    uint8_t historical;
    uint8_t retire;
} sample_t;

#include "migration_vectors.h"

static const fee_v2_key_t keys[] = {{16, 17}, {17, 8}};
static const fee_v2_config_t cfg = {0x10203040U, {0, 1024, 2048}, 1024, 2, keys};
static uint8_t media[3072];
static bool used[384];
static uint8_t unreadable;
static fee_v2_job_t job;
static fee_v2_mount_t result;
static fee_v2_ref_t refs[2];

static bool accessible(uint8_t zone, uint16_t off, uint16_t size)
{
    if (zone >= 3U || size == 0U || (uint32_t)off + size > 1024U) {
        return false;
    }
    return (unreadable & (1U << zone)) == 0U;
}

static bool read_image(void *context, uint8_t zone, uint16_t off, uint8_t *out, uint16_t size)
{
    (void)context;
    if (!accessible(zone, off, size)) {
        return false;
    }
    memcpy(out, media + zone * 1024U + off, size);
    return true;
}

static fee_v2_probe_t probe_image(void *context, uint8_t zone, uint16_t off, uint16_t size)
{
    (void)context;
    if (!accessible(zone, off, size) || off % 8U != 0U || size % 8U != 0U) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    unsigned start = zone * 1024U + off;
    for (unsigned i = start; i < start + size; ++i) {
        if (used[i / 8U] || media[i] != 0xffU) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    return FEE_V2_PROBE_BLANK;
}

static bool check_sample(const sample_t *sample)
{
    static const fee_v2_io_t io = {NULL, read_image, probe_image};
    if (sample->first > sample->end || sample->end > sizeof(changes) / sizeof(changes[0])) {
        return false;
    }
    for (unsigned i = sample->first; i < sample->end; ++i) {
        const change_t *change = &changes[i];
        if (change->address % 8U != 0U || change->address >= sizeof(media)) {
            return false;
        }
        memcpy(media + change->address, change->data, 8U);
        used[change->address / 8U] = change->used;
    }
    unreadable = sample->unreadable;
    /* 只复用介质镜像。丢弃前一次扫描的索引和作业状态。 */
    memset(&job, 0, sizeof(job));
    memset(refs, 0, sizeof(refs));
    if (!fee_v2_mount_begin(&job, &cfg, &io, refs, 2U, &result)) {
        return false;
    }
    fee_v2_step_t state = FEE_V2_STEP_BUSY;
    for (unsigned step = 0; step < 4096U && state == FEE_V2_STEP_BUSY; ++step) {
        state = fee_v2_job_step(&job);
    }
    if (state != FEE_V2_STEP_DONE || result.state != sample->state) {
        return false;
    }
    if (result.current != sample->current || result.previous != sample->previous) {
        return false;
    }
    if (result.historical != sample->historical || result.retire != sample->retire) {
        return false;
    }
    if (result.current == FEE_V2_ABSENT_ZONE) {
        for (unsigned i = 0; i < 2U; ++i) {
            if (refs[i].data_offset != FEE_V2_ABSENT_OFFSET || refs[i].slot_offset != FEE_V2_ABSENT_OFFSET) {
                return false;
            }
        }
        return true;
    }
    if (result.zones[result.current].closed_tail != (result.current == 1U)) {
        return false;
    }
    if (refs[0].data_offset != 64U || refs[0].slot_offset != 944U) {
        return false;
    }
    return refs[1].data_offset == 88U && refs[1].slot_offset == 928U;
}

static int run_batch(unsigned batch)
{
    unsigned count = sizeof(samples) / sizeof(samples[0]) / 4U;
    memset(media, 0xff, sizeof(media));
    memset(used, 0, sizeof(used));
    for (unsigned i = 0; i < count; ++i) {
        if (!check_sample(&samples[batch * count + i])) {
            printf("GC mismatch batch=%u row=%u\n", batch, i);
            return 1;
        }
    }
    printf("GC PASS batch=%u count=%u\n", batch, count);
    return 0;
}

#if defined(FEE_MIGRATION_EVB)
static int cmd_migration(int argc, char **argv)
{
    if (argc != 2 || argv[1][0] < '0' || argv[1][0] > '3') {
        return 1;
    }
    return run_batch((unsigned)(argv[1][0] - '0'));
}
DECLARE_CMD(fee_migration_test) = {"FEEGC", cmd_migration, "RAM GC replay 0..3"};
#else
int main(void)
{
    for (unsigned i = 0; i < 4U; ++i) {
        if (run_batch(i) != 0) {
            return 1;
        }
    }
    return 0;
}
#endif
