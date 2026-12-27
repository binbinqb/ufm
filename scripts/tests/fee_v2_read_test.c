/**
 * @file fee_v2_read_test.c
 * @brief Replay read-only images and inject errors after successful mounting.
 * @author OpenAI Codex
 * @date 2026-12-27
 */
#include "fee_v2_read.h"
#include <stdio.h>
#include <string.h>
#if defined(FEE_READ_EVB)
#include "ulp/sys.h"
#include "shell/cmd.h"
#endif

typedef struct {
    uint8_t image[3072];
    fee_v2_mount_state_t state;
    bool present;
    uint8_t first[17];
    uint8_t second[8];
} fixture_t;

#include "read_vectors.h"

static const fee_v2_key_t keys[] = {{16, 17}, {17, 8}};
static const fee_v2_config_t cfg = {0x10203040U, {0, 1024, 2048}, 1024, 2, keys};
static const fee_v2_key_t large_keys[] = {{15, 8}, {16, 1201}};
static const fee_v2_config_t large_cfg = {0x10203040U, {0, 3072, 6144}, 3072, 2, large_keys};
static fee_v2_job_t mount;
static fee_v2_mount_t roles;
static fee_v2_ref_t refs[2];
static fee_v2_read_t reader;
static uint8_t work[1202];
static const uint8_t *image;
static unsigned span;
static unsigned calls;
static unsigned fail_at;
static unsigned flip_at;
static unsigned flip_byte;
static bool invalid;

#define CHECK(test) do { if (!(test)) { printf("read mismatch line=%u\n", (unsigned)__LINE__); return false; } } while (0)

static bool accessible(uint8_t zone, unsigned offset, unsigned size)
{
    ++calls;
    if (zone >= 3U || size == 0U || offset + size > span) {
        invalid = true;
        return false;
    }
    if (offset / 1024U != (offset + size - 1U) / 1024U) {
        invalid = true;
        return false;
    }
    return true;
}

static bool read_image(void *ctx, uint8_t zone, uint16_t off, uint8_t *dst, uint16_t size)
{
    (void)ctx;
    if (!accessible(zone, off, size) || size > 64U) {
        return false;
    }
    memcpy(dst, image + zone * span + off, size);
    if (calls == flip_at && flip_byte < size) {
        dst[flip_byte] ^= 1U;
    }
    /* 模拟 DMA 已改动目标缓冲后才报告读取失败。 */
    return calls != fail_at;
}

static fee_v2_probe_t probe_image(void *ctx, uint8_t zone, uint16_t off, uint16_t size)
{
    (void)ctx;
    if (!accessible(zone, off, size)) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    for (unsigned i = 0; i < size; ++i) {
        if (image[zone * span + off + i] != 0xffU) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    return FEE_V2_PROBE_BLANK;
}

static bool open_image(const fee_v2_config_t *config, const uint8_t *bytes)
{
    static const fee_v2_io_t io = {NULL, read_image, probe_image};
    image = bytes;
    span = config->zone_bytes;
    fail_at = 0U;
    flip_at = 0U;
    invalid = false;
    CHECK(fee_v2_mount_begin(&mount, config, &io, refs, config->key_count, &roles));
    CHECK(fee_v2_read_begin(&reader, &mount, 16U, work, sizeof(work)) == FEE_V2_READ_UNAVAILABLE);
    fee_v2_step_t step = FEE_V2_STEP_BUSY;
    for (unsigned i = 0; i < 8192U && step == FEE_V2_STEP_BUSY; ++i) {
        step = fee_v2_job_step(&mount);
    }
    CHECK(step == FEE_V2_STEP_DONE && !invalid);
    calls = 0U;
    return true;
}

static bool read_key(uint16_t key, uint16_t size, fee_v2_read_status_t expected, unsigned cancel)
{
    uint16_t length = 0U;
    calls = 0U;
    memset(work, 0xa5, sizeof(work));
    fee_v2_read_status_t status = fee_v2_read_begin(&reader, &mount, key, work, size);
    CHECK(calls == 0U);
    while (status == FEE_V2_READ_BUSY) {
        CHECK(fee_v2_read_value(&reader, &length) == NULL && length == 0U);
        CHECK(fee_v2_read_begin(&reader, &mount, key, work, size) == FEE_V2_READ_INVALID);
        if (calls == cancel) {
            CHECK(fee_v2_read_cancel(&reader));
            status = fee_v2_read_step(&reader);
            break;
        }
        unsigned before = calls;
        status = fee_v2_read_step(&reader);
        CHECK(calls <= before + 1U && calls < 64U);
        CHECK(calls > before || status != FEE_V2_READ_BUSY);
    }
    CHECK(!invalid && status == expected && work[size] == 0xa5U);
    unsigned before = calls;
    CHECK(!fee_v2_read_cancel(&reader));
    CHECK(fee_v2_read_step(&reader) == expected && calls == before);
    const uint8_t *value = fee_v2_read_value(&reader, &length);
    if (status == FEE_V2_READ_OK) {
        CHECK(value == work && length == size);
    } else {
        CHECK(value == NULL && length == 0U);
    }
    return true;
}

static bool test_images(void)
{
    for (unsigned i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i) {
        const fixture_t *row = &fixtures[i];
        CHECK(open_image(&cfg, row->image));
        CHECK(roles.state == row->state);
        if (roles.current == FEE_V2_ABSENT_ZONE) {
            CHECK(read_key(16, 17, FEE_V2_READ_UNAVAILABLE, 99));
            CHECK(calls == 0U);
        } else if (!row->present) {
            CHECK(read_key(16, 17, FEE_V2_READ_MISSING, 99));
            CHECK(calls == 0U);
        } else {
            CHECK(read_key(16, 17, FEE_V2_READ_OK, 99));
            CHECK(calls == 3U && memcmp(work, row->first, 17U) == 0);
            CHECK(read_key(17, 8, FEE_V2_READ_OK, 99));
            CHECK(calls == 2U && memcmp(work, row->second, 8U) == 0);
        }
    }
    CHECK(read_key(17, 8, FEE_V2_READ_OK, 99));
    CHECK(memcmp(work, "constant", 8U) == 0);
    CHECK(read_key(18, 17, FEE_V2_READ_INVALID, 99));
    CHECK(read_key(16, 16, FEE_V2_READ_INVALID, 99));
    CHECK(fee_v2_read_begin(&reader, &mount, 16, NULL, 17) == FEE_V2_READ_INVALID);
    CHECK(fee_v2_read_step(NULL) == FEE_V2_READ_INVALID);
    CHECK(!fee_v2_read_cancel(NULL));
    CHECK(fee_v2_read_value(&reader, NULL) == NULL);
    return true;
}

static bool test_faults(void)
{
    for (unsigned byte = 0; byte < 16U; ++byte) {
        CHECK(open_image(&cfg, fixtures[2].image));
        flip_at = 1U;
        flip_byte = byte;
        CHECK(read_key(16, 17, FEE_V2_READ_CORRUPT, 99));
    }
    CHECK(open_image(&cfg, fixtures[2].image));
    refs[0].slot_offset = 0xffffU;
    CHECK(read_key(16, 17, FEE_V2_READ_CORRUPT, 99));
    CHECK(calls == 0U);
    CHECK(open_image(&large_cfg, large_image));
    CHECK(read_key(16, 1201, FEE_V2_READ_OK, 99));
    for (unsigned i = 0; i < 1201U; ++i) {
        CHECK(work[i] == i % 251U);
    }
    unsigned total = calls;
    for (unsigned i = 1; i <= total; ++i) {
        CHECK(open_image(&large_cfg, large_image));
        fail_at = i;
        CHECK(read_key(16, 1201, FEE_V2_READ_IO_ERROR, 99));
        CHECK(calls == i);
        CHECK(open_image(&large_cfg, large_image));
        flip_at = i;
        flip_byte = 0U;
        CHECK(read_key(16, 1201, FEE_V2_READ_CORRUPT, 99));
        CHECK(open_image(&large_cfg, large_image));
        CHECK(read_key(16, 1201, FEE_V2_READ_CANCELLED, i - 1U));
        CHECK(calls == i - 1U);
    }
    printf("read cuts=%u\n", total);
    return true;
}

static int test_read(void)
{
    if (!test_images() || !test_faults()) {
        return 1;
    }
    printf("READ PASS images=%u job=%u\n", (unsigned)(sizeof(fixtures) / sizeof(fixtures[0])),
        (unsigned)sizeof(reader));
    return 0;
}

#if defined(FEE_READ_EVB)
static int cmd_read_test(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return test_read();
}
DECLARE_CMD(read_test) = {"FEEREAD", cmd_read_test, "RAM key read"};
#else
int main(void)
{
    return test_read();
}
#endif
