/**
 * @file fee_v2_append_host.c
 * @brief Exercise incremental FEE V2 append against checked Host media.
 * @details fixture -> fresh mount -> append step -> independent cold mount.
 *          Inject callback faults and cancellation without invoking physical Flash.
 * @author binbina <qingbinjia@qq.com>
 * @date 2026-12-26
 */
#include "fee_v2_append.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE (1024U)
#define NONE (UINT32_MAX)
#define MAX_STEPS (10000000UL)
#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "check failed line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

typedef enum {
    GOOD = 0,
    IO_FAIL,
    READ_MISMATCH,
    PROGRAM_REJECT,
    PROGRAM_TORN,
    PROGRAM_UNKNOWN,
    PROGRAM_BAD_OK,
    PROGRAM_INVALID,
    CANCEL,
    PADDING_BAD_OK,
    PROBE_OCCUPIED
} fault_t;

typedef struct {
    uint8_t zone;
    uint16_t offset;
    uint8_t bytes[8];
} phrase_t;

typedef struct {
    const fee_v2_config_t *cfg;
    uint8_t *raw;
    uint8_t *used;
    const phrase_t *plan;
    unsigned plan_count;
    unsigned calls;
    unsigned reads;
    unsigned probes;
    unsigned attempted;
    unsigned launched;
    unsigned invalid;
    unsigned faults;
    unsigned max_read;
    unsigned max_probe;
    unsigned max_step_calls;
    uint32_t fail_at;
    fault_t fault;
    bool enforce_plan;
    char *trace;
    bool blank_phrase;
    bool expect_ff_data;
    uint8_t ff_zone;
    uint16_t ff_offset;
    unsigned ff_probes;
    uint8_t blank_zone;
    uint16_t blank_offset;
    uint8_t unavailable;
    bool late_pending;
    phrase_t late;
} media_t;

static bool valid(media_t *m, uint8_t zone, uint16_t off, uint16_t length, bool aligned, unsigned limit)
{
    uint32_t span = m->cfg->zone_bytes;
    if (zone >= 3U || length == 0U || off > span || length > span - off || length > limit) {
        ++m->invalid;
        return false;
    }
    uint32_t addr = m->cfg->zone_offsets[zone] + off;
    if (addr / PAGE != (addr + length - 1U) / PAGE) {
        ++m->invalid;
        return false;
    }
    if (aligned && (off % 8U != 0U || length % 8U != 0U)) {
        ++m->invalid;
        return false;
    }
    return true;
}

static size_t address(const media_t *m, uint8_t zone, uint16_t off)
{
    return (size_t)zone * m->cfg->zone_bytes + off;
}

static bool all_ff(const uint8_t *bytes, unsigned length)
{
    for (unsigned i = 0U; i < length; ++i) {
        if (bytes[i] != 0xffU) {
            return false;
        }
    }
    return true;
}

static bool read_cb(void *context, uint8_t zone, uint16_t off, uint8_t *dst, uint16_t length)
{
    media_t *m = context;
    if (m->trace != NULL) {
        m->trace[m->calls] = 'r';
    }
    ++m->calls;
    ++m->reads;
    m->blank_phrase = false;
    if (length > m->max_read) {
        m->max_read = length;
    }
    if (!valid(m, zone, off, length, false, 64U) || dst == NULL) {
        ++m->invalid;
        return false;
    }
    if ((m->unavailable & (1U << zone)) != 0U || (m->fault == IO_FAIL && m->calls == m->fail_at)) {
        ++m->faults;
        memset(dst, 0xa5, (size_t)length / 2U + 1U);
        return false;
    }
    memcpy(dst, m->raw + address(m, zone, off), length);
    if (m->fault == READ_MISMATCH && m->calls == m->fail_at) {
        ++m->faults;
        dst[length - 1U] ^= 1U;
    }
    return true;
}

static fee_v2_probe_t probe_cb(void *context, uint8_t zone, uint16_t off, uint16_t length)
{
    media_t *m = context;
    if (m->trace != NULL) {
        m->trace[m->calls] = 'p';
    }
    ++m->calls;
    ++m->probes;
    m->blank_phrase = false;
    if (length > m->max_probe) {
        m->max_probe = length;
    }
    if (!valid(m, zone, off, length, true, PAGE)) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    if ((m->unavailable & (1U << zone)) != 0U || (m->fault == IO_FAIL && m->calls == m->fail_at)) {
        ++m->faults;
        return FEE_V2_PROBE_UNKNOWN;
    }
    size_t base = address(m, zone, off);
    if (!all_ff(m->raw + base, length)) {
        return FEE_V2_PROBE_OCCUPIED;
    }
    for (unsigned i = 0U; i < length / 8U; ++i) {
        if (m->used[base / 8U + i] != 0U) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    if (m->fault == PROBE_OCCUPIED && m->calls == m->fail_at) {
        ++m->faults;
        return FEE_V2_PROBE_OCCUPIED;
    }
    if (length == 8U) {
        if (m->expect_ff_data && zone == m->ff_zone && off == m->ff_offset) {
            ++m->ff_probes;
        }
        m->blank_phrase = true;
        m->blank_zone = zone;
        m->blank_offset = off;
    }
    return FEE_V2_PROBE_BLANK;
}

static void program_bytes(media_t *m, uint8_t zone, uint16_t off, const uint8_t bytes[8], unsigned count)
{
    size_t base = address(m, zone, off);
    for (unsigned i = 0U; i < count; ++i) {
        m->raw[base + i] &= bytes[i];
    }
    m->used[base / 8U] = 1U;
}

static fee_v2_program_result_t program_cb(void *context, uint8_t zone, uint16_t off, const uint8_t bytes[8])
{
    media_t *m = context;
    if (m->trace != NULL) {
        m->trace[m->calls] = 'w';
    }
    ++m->calls;
    ++m->attempted;
    if (!valid(m, zone, off, 8U, true, 8U) || bytes == NULL) {
        ++m->invalid;
        return FEE_V2_PROGRAM_REJECTED;
    }
    size_t base = address(m, zone, off);
    if (!m->blank_phrase || zone != m->blank_zone || off != m->blank_offset
        || m->used[base / 8U] != 0U || !all_ff(m->raw + base, 8U) || all_ff(bytes, 8U)) {
        ++m->invalid;
        return FEE_V2_PROGRAM_REJECTED;
    }
    m->blank_phrase = false;
    if (!m->enforce_plan || m->attempted > m->plan_count) {
        ++m->invalid;
        return FEE_V2_PROGRAM_REJECTED;
    }
    const phrase_t *p = &m->plan[m->attempted - 1U];
    if (p->zone != zone || p->offset != off || memcmp(p->bytes, bytes, 8U) != 0) {
        ++m->invalid;
        return FEE_V2_PROGRAM_REJECTED;
    }
    if (m->attempted == m->fail_at) {
        switch (m->fault) {
        case PROGRAM_REJECT:
            ++m->faults;
            return FEE_V2_PROGRAM_REJECTED;
        case PROGRAM_TORN:
            ++m->faults;
            ++m->launched;
            program_bytes(m, zone, off, bytes, 4U);
            return FEE_V2_PROGRAM_FAILED;
        case PROGRAM_UNKNOWN:
        case PROGRAM_INVALID:
            ++m->faults;
            ++m->launched;
            m->late_pending = true;
            m->late = *p;
            if (m->fault == PROGRAM_INVALID) {
                return (fee_v2_program_result_t)99;
            }
            return FEE_V2_PROGRAM_UNKNOWN;
        case PROGRAM_BAD_OK:
        case PADDING_BAD_OK:
            ++m->faults;
            ++m->launched;
            program_bytes(m, zone, off, bytes, 8U);
            if (m->fault == PADDING_BAD_OK) {
                m->raw[base + 7U] &= 0xfeU;
            } else {
                /* Simulate a readably corrupted successful program. */
                m->raw[base] ^= 1U;
            }
            return FEE_V2_PROGRAM_OK;
        default:
            break;
        }
    }
    ++m->launched;
    program_bytes(m, zone, off, bytes, 8U);
    return FEE_V2_PROGRAM_OK;
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool absent(const fee_v2_ref_t *map, size_t count)
{
    for (size_t i = 0U; i < count; ++i) {
        if (map[i].data_offset != FEE_V2_ABSENT_OFFSET || map[i].slot_offset != FEE_V2_ABSENT_OFFSET) {
            return false;
        }
    }
    return true;
}

static bool same_map(const fee_v2_ref_t *a, const fee_v2_ref_t *b, size_t count)
{
    for (size_t i = 0U; i < count; ++i) {
        if (a[i].data_offset != b[i].data_offset || a[i].slot_offset != b[i].slot_offset) {
            return false;
        }
    }
    return true;
}

static int snapshot(media_t *m, FILE *out, const char *reason, unsigned point, unsigned step,
    const fee_v2_append_result_t *result, const fee_v2_ref_t *map)
{
    media_t cold = *m;
    fee_v2_io_t io = {&cold, read_cb, probe_cb};
    fee_v2_mount_t mount;
    fee_v2_ref_t *refs = malloc(m->cfg->key_count * sizeof(*refs));
    CHECK(refs != NULL);
    cold.trace = NULL;
    cold.fault = GOOD;
    cold.fail_at = NONE;
    cold.invalid = 0U;
    cold.calls = 0U;
    CHECK(fee_v2_mount(m->cfg, &io, refs, m->cfg->key_count, &mount));
    CHECK(cold.invalid == 0U);
    if (result->status == FEE_V2_APPEND_SUCCESS) {
        CHECK(mount.state == FEE_V2_MOUNT_CURRENT);
        CHECK(mount.current == result->mount.current);
        CHECK(mount.previous == result->mount.previous);
        CHECK(mount.zones[mount.current].entries == result->mount.zones[mount.current].entries);
        CHECK(mount.zones[mount.current].data_end == result->mount.zones[mount.current].data_end);
        CHECK(!result->mount.zones[mount.current].closed_tail);
        CHECK(same_map(refs, map, m->cfg->key_count));
    }
    printf("row %s %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u",
           reason, point, step, (unsigned)result->status,
           (unsigned)result->program_attempted, (unsigned)result->media_may_have_changed,
           (unsigned)result->commit_attempted, (unsigned)result->last_program,
           m->calls, m->attempted, m->launched, m->faults, (unsigned)mount.state,
           (unsigned)mount.current, (unsigned)mount.previous, (unsigned)mount.historical);
    for (unsigned i = 0U; i < m->cfg->key_count; ++i) {
        printf(" %u:%u", (unsigned)refs[i].data_offset, (unsigned)refs[i].slot_offset);
    }
    printf("\n");
    size_t n = (size_t)m->cfg->zone_bytes * 3U;
    CHECK(fwrite(m->raw, 1U, n, out) == n);
    CHECK(fwrite(m->used, 1U, n / 8U, out) == n / 8U);
    free(refs);
    return 0;
}

static const char *fault_name(fault_t fault)
{
    switch (fault) {
    case GOOD: return "success";
    case IO_FAIL: return "io-fail";
    case READ_MISMATCH: return "read-mismatch";
    case PROGRAM_REJECT: return "reject";
    case PROGRAM_TORN: return "torn";
    case PROGRAM_UNKNOWN: return "unknown";
    case PROGRAM_BAD_OK: return "bad-ok";
    case PROGRAM_INVALID: return "invalid-program";
    case CANCEL: return "cancel";
    case PADDING_BAD_OK: return "padding";
    case PROBE_OCCUPIED: return "occupied";
    default: return "unexpected";
    }
}

static int run(media_t *m, FILE *out, uint16_t key, const uint8_t *payload, uint16_t length,
    fault_t fault, uint32_t point, bool cuts, unsigned *steps, unsigned *calls)
{
    fee_v2_append_job_t job = {0};
    fee_v2_append_io_t io = {{m, read_cb, probe_cb}, program_cb};
    fee_v2_append_result_t result;
    fee_v2_ref_t *refs = malloc(m->cfg->key_count * sizeof(*refs));
    CHECK(refs != NULL);
    memset(refs, 0xa5, m->cfg->key_count * sizeof(*refs));
    memset(&result, 0xa5, sizeof(result));
    m->calls = m->reads = m->probes = 0U;
    m->attempted = m->launched = m->faults = m->invalid = 0U;
    m->max_read = m->max_probe = m->max_step_calls = m->ff_probes = 0U;
    m->blank_phrase = m->late_pending = false;
    m->fault = fault;
    m->fail_at = point;
    fee_v2_append_status_t status = FEE_V2_APPEND_REJECTED;
    bool accepted = fee_v2_append_begin(&job, m->cfg, &io, refs, m->cfg->key_count, key, payload, length, &result);
    CHECK(m->calls == 0U);
    CHECK(result.mount.current == FEE_V2_ABSENT_ZONE);
    unsigned tick = 0U;
    bool cancelled = false;
    if (accepted) {
        status = FEE_V2_APPEND_BUSY;
        /* Reentry cannot replace any caller-owned state. */
        fee_v2_append_result_t untouched;
        memset(&untouched, 0xa5, sizeof(untouched));
        uint8_t before[sizeof(untouched)];
        memcpy(before, &untouched, sizeof(before));
        CHECK(!fee_v2_append_begin(&job, m->cfg, &io, refs, m->cfg->key_count, key, payload, length, &untouched));
        CHECK(memcmp(before, &untouched, sizeof(before)) == 0 && m->calls == 0U);
        if (cuts) {
            CHECK(snapshot(m, out, "cut", point, tick, &result, refs) == 0);
        }
        while (status == FEE_V2_APPEND_BUSY) {
            unsigned before_calls = m->calls;
            if (fault == CANCEL && tick == point) {
                CHECK(fee_v2_append_cancel(&job));
                CHECK(m->calls == before_calls);
                cancelled = true;
            }
            if (cancelled) {
                CHECK(fee_v2_append_cancel(&job));
                CHECK(m->calls == before_calls);
            }
            status = fee_v2_append_step(&job);
            ++tick;
            CHECK(tick < MAX_STEPS && m->invalid == 0U);
            CHECK(m->calls - before_calls <= 1U);
            if (m->calls - before_calls > m->max_step_calls) {
                m->max_step_calls = m->calls - before_calls;
            }
            if (cancelled) {
                CHECK(m->calls == before_calls);
            }
            if (status == FEE_V2_APPEND_BUSY) {
                CHECK(result.mount.current == FEE_V2_ABSENT_ZONE);
            }
            if (cuts) {
                CHECK(snapshot(m, out, "cut", point, tick, &result, refs) == 0);
            }
        }
    }
    CHECK(result.status == status);
    CHECK(m->invalid == 0U);
    if (status != FEE_V2_APPEND_SUCCESS) {
        CHECK(result.mount.current == FEE_V2_ABSENT_ZONE);
        if (accepted) {
            CHECK(absent(refs, m->cfg->key_count));
        }
    }
    CHECK(result.program_attempted == (m->attempted != 0U));
    CHECK(result.media_may_have_changed == (m->launched != 0U));
    if (m->plan_count > 0U) {
        CHECK(result.commit_attempted == (m->attempted == m->plan_count));
    }
    if (fault == GOOD && m->plan_count > 0U) {
        CHECK(status == FEE_V2_APPEND_SUCCESS && m->attempted == m->plan_count);
        if (m->expect_ff_data) {
            CHECK(m->ff_probes != 0U);
        }
    }
    if (fault == GOOD && m->plan_count == 0U) {
        CHECK(status == FEE_V2_APPEND_REJECTED && m->attempted == 0U);
    }
    if (fault >= PROGRAM_REJECT && fault <= PROGRAM_INVALID && fault != CANCEL) {
        CHECK(status != FEE_V2_APPEND_SUCCESS && m->faults == 1U);
        if (fault == PROGRAM_BAD_OK && point <= m->plan_count - 2U) {
            /* The independent payload readback happens after all data phrases,
             * but no descriptor or commit may follow a known mismatch. */
            CHECK(m->attempted >= point && m->attempted <= m->plan_count - 2U);
        } else {
            CHECK(m->attempted == point);
        }
        if (fault == PROGRAM_UNKNOWN || fault == PROGRAM_INVALID) {
            CHECK(status == FEE_V2_APPEND_UNKNOWN);
            CHECK(result.last_program == FEE_V2_PROGRAM_UNKNOWN);
        }
    }
    if (fault == PADDING_BAD_OK) {
        CHECK(status != FEE_V2_APPEND_SUCCESS && m->faults == 1U && m->attempted == point);
        CHECK(!result.commit_attempted);
    }
    if (fault == IO_FAIL || fault == READ_MISMATCH || fault == PROBE_OCCUPIED) {
        CHECK(status != FEE_V2_APPEND_SUCCESS && m->faults > 0U);
        if (result.commit_attempted) {
            CHECK(status == FEE_V2_APPEND_UNKNOWN);
        }
    }
    if (fault == PROGRAM_REJECT) {
        if (m->launched == 0U) {
            CHECK(status == FEE_V2_APPEND_REJECTED);
        } else {
            CHECK(status == FEE_V2_APPEND_FAILED);
        }
        CHECK(result.last_program == FEE_V2_PROGRAM_REJECTED);
    }
    if (fault == PROGRAM_TORN || fault == PROGRAM_BAD_OK) {
        if (result.commit_attempted) {
            CHECK(status == FEE_V2_APPEND_UNKNOWN);
        } else {
            CHECK(status == FEE_V2_APPEND_FAILED);
        }
    }
    if (fault == CANCEL) {
        CHECK(cancelled);
        CHECK(status == FEE_V2_APPEND_CANCELLED || status == FEE_V2_APPEND_UNKNOWN);
        if (result.commit_attempted) {
            CHECK(status == FEE_V2_APPEND_UNKNOWN);
        } else {
            CHECK(status == FEE_V2_APPEND_CANCELLED);
        }
    }
    unsigned stopped = m->calls;
    CHECK(fee_v2_append_step(&job) == status);
    CHECK(fee_v2_append_step(&job) == status);
    CHECK(!fee_v2_append_cancel(&job));
    CHECK(m->calls == stopped);
    CHECK(snapshot(m, out, fault_name(fault), point, tick, &result, refs) == 0);
    if (m->late_pending) {
        /* Emulate external eventual hardware completion, after terminal return. */
        program_bytes(m, m->late.zone, m->late.offset, m->late.bytes, 8U);
        CHECK(fee_v2_append_step(&job) == FEE_V2_APPEND_UNKNOWN);
        CHECK(result.status == FEE_V2_APPEND_UNKNOWN && result.mount.current == FEE_V2_ABSENT_ZONE);
        CHECK(m->calls == stopped);
        CHECK(snapshot(m, out, "late", point, tick, &result, refs) == 0);
    }
    *steps = tick;
    *calls = m->calls;
    /* Invalid restart after terminal must not leave an apparently valid result. */
    CHECK(!fee_v2_append_begin(&job, m->cfg, &io, refs, 0U, key, payload, length, &result));
    CHECK(result.mount.current == FEE_V2_ABSENT_ZONE && result.status == FEE_V2_APPEND_REJECTED);
    CHECK(fee_v2_append_step(&job) == FEE_V2_APPEND_REJECTED && m->calls == stopped);
    free(refs);
    return 0;
}

static int invalid_api_checks(media_t *m, const uint8_t *payload)
{
    fee_v2_append_job_t job = {0};
    fee_v2_append_io_t io = {{m, read_cb, probe_cb}, program_cb};
    fee_v2_append_io_t invalid_io = io;
    fee_v2_append_result_t result;
    fee_v2_ref_t *map = malloc(m->cfg->key_count * sizeof(*map));
    CHECK(map != NULL);
    uint16_t key = m->cfg->keys[0].key;
    uint16_t length = m->cfg->keys[0].length;
    size_t count = m->cfg->key_count;
    CHECK(fee_v2_append_step(&job) == FEE_V2_APPEND_REJECTED);
    CHECK(!fee_v2_append_cancel(&job));
    CHECK(fee_v2_append_step(NULL) == FEE_V2_APPEND_REJECTED);
    CHECK(!fee_v2_append_cancel(NULL));
    CHECK(!fee_v2_append_begin(NULL, m->cfg, &io, map, count, key, payload, length, &result));
    CHECK(result.mount.current == FEE_V2_ABSENT_ZONE);
    CHECK(!fee_v2_append_begin(&job, NULL, &io, map, count, key, payload, length, &result));
    CHECK(!fee_v2_append_begin(&job, m->cfg, NULL, map, count, key, payload, length, &result));
    CHECK(!fee_v2_append_begin(&job, m->cfg, &io, NULL, count, key, payload, length, &result));
    CHECK(!fee_v2_append_begin(&job, m->cfg, &io, map, count, key, NULL, length, &result));
    CHECK(!fee_v2_append_begin(&job, m->cfg, &io, map, count, key, payload, length, NULL));
    CHECK(!fee_v2_append_begin(&job, m->cfg, &io, map, count + 1U, key, payload, length, &result));
    invalid_io.program = NULL;
    CHECK(!fee_v2_append_begin(&job, m->cfg, &invalid_io, map, count, key, payload, length, &result));
    invalid_io = io;
    invalid_io.observe.read = NULL;
    CHECK(!fee_v2_append_begin(&job, m->cfg, &invalid_io, map, count, key, payload, length, &result));
    invalid_io = io;
    invalid_io.observe.probe = NULL;
    CHECK(!fee_v2_append_begin(&job, m->cfg, &invalid_io, map, count, key, payload, length, &result));
    CHECK(result.status == FEE_V2_APPEND_REJECTED && result.mount.current == FEE_V2_ABSENT_ZONE);
    CHECK(fee_v2_append_step(&job) == FEE_V2_APPEND_REJECTED && m->calls == 0U);
    /* Overlapping zones must fail incremental config validation before any I/O. */
    fee_v2_config_t invalid_cfg = *m->cfg;
    invalid_cfg.zone_offsets[1] = invalid_cfg.zone_offsets[0];
    if (fee_v2_append_begin(&job, &invalid_cfg, &io, map, count, key, payload, length, &result)) {
        unsigned steps = 0U;
        while (fee_v2_append_step(&job) == FEE_V2_APPEND_BUSY) {
            ++steps;
            CHECK(steps < count * 3U + 64U);
            CHECK(m->calls == 0U && result.mount.current == FEE_V2_ABSENT_ZONE);
        }
        CHECK(absent(map, count));
    }
    CHECK(result.status == FEE_V2_APPEND_REJECTED && result.mount.current == FEE_V2_ABSENT_ZONE);
    CHECK(m->calls == 0U && !result.program_attempted && !result.media_may_have_changed);
    free(map);
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(argc == 4);
    FILE *f = fopen(argv[1], "rb");
    FILE *out = fopen(argv[2], "wb");
    uint8_t prefix[20], fields[4], item[11], unavailable;
    fee_v2_config_t cfg;
    media_t m = {0};
    CHECK(f != NULL && out != NULL);
    CHECK(fread(prefix, 1U, sizeof(prefix), f) == sizeof(prefix));
    cfg.layout_id = get32(prefix);
    cfg.zone_bytes = get16(prefix + 4);
    cfg.key_count = get16(prefix + 6);
    for (unsigned i = 0U; i < 3U; ++i) {
        cfg.zone_offsets[i] = get32(prefix + 8U + 4U * i);
    }
    fee_v2_key_t *keys = malloc(cfg.key_count * sizeof(*keys));
    size_t n = (size_t)cfg.zone_bytes * 3U;
    uint8_t *initial = malloc(n);
    uint8_t *initial_used = malloc(n / 8U);
    m.raw = malloc(n);
    m.used = malloc(n / 8U);
    CHECK(keys && initial && initial_used && m.raw && m.used);
    cfg.keys = keys;
    m.cfg = &cfg;
    for (unsigned i = 0U; i < cfg.key_count; ++i) {
        CHECK(fread(fields, 1U, sizeof(fields), f) == sizeof(fields));
        keys[i].key = get16(fields);
        keys[i].length = get16(fields + 2);
    }
    CHECK(fread(initial, 1U, n, f) == n);
    CHECK(fread(initial_used, 1U, n / 8U, f) == n / 8U);
    CHECK(fread(&unavailable, 1U, 1U, f) == 1U);
    CHECK(fread(fields, 1U, sizeof(fields), f) == sizeof(fields));
    uint16_t key = get16(fields);
    uint16_t length = get16(fields + 2);
    uint8_t *payload = malloc((size_t)length + 1U);
    CHECK(payload != NULL && fread(payload, 1U, length, f) == length);
    CHECK(fread(fields, 1U, 2U, f) == 2U);
    m.plan_count = get16(fields);
    phrase_t *plan = malloc((m.plan_count + 1U) * sizeof(*plan));
    CHECK(plan != NULL);
    for (unsigned i = 0U; i < m.plan_count; ++i) {
        CHECK(fread(item, 1U, sizeof(item), f) == sizeof(item));
        plan[i].zone = item[0];
        plan[i].offset = get16(item + 1);
        memcpy(plan[i].bytes, item + 3, 8U);
    }
    CHECK(fgetc(f) == EOF);
    m.plan = plan;
    /* When the first logical phrase is all FF, it is omitted from the
     * independent program plan but must still be separately proven blank. */
    if (m.plan_count >= 2U && length > 0U) {
        unsigned first = length;
        if (first > 8U) {
            first = 8U;
        }
        if (all_ff(payload, first)) {
            m.expect_ff_data = true;
            m.ff_zone = plan[m.plan_count - 2U].zone;
            m.ff_offset = get16(plan[m.plan_count - 2U].bytes + 4);
        }
    }
    m.enforce_plan = true;
    m.unavailable = unavailable;
    uint8_t *api_payload = calloc(cfg.keys[0].length, 1U);
    CHECK(api_payload != NULL);
    CHECK(invalid_api_checks(&m, api_payload) == 0);
    free(api_payload);
    memcpy(m.raw, initial, n);
    memcpy(m.used, initial_used, n / 8U);
    unsigned steps, calls, dummy_steps, dummy_calls;
    bool exhaustive = strcmp(argv[3], "exhaustive") == 0;
    bool cuts = strcmp(argv[3], "happy") != 0;
    char *trace = NULL;
    if (exhaustive) {
        trace = malloc(MAX_STEPS);
        CHECK(trace != NULL);
        m.trace = trace;
    }
    CHECK(run(&m, out, key, payload, length, GOOD, NONE, cuts, &steps, &calls) == 0);
    m.trace = NULL;
    unsigned max_read = m.max_read;
    unsigned max_probe = m.max_probe;
    if (exhaustive) {
        for (unsigned i = 1U; i <= m.plan_count; ++i) {
            for (fault_t fault = PROGRAM_REJECT; fault <= PROGRAM_INVALID; ++fault) {
                memcpy(m.raw, initial, n);
                memcpy(m.used, initial_used, n / 8U);
                CHECK(run(&m, out, key, payload, length, fault, i, false, &dummy_steps, &dummy_calls) == 0);
            }
        }
        bool has_programmed = false;
        for (unsigned i = 1U; i <= calls; ++i) {
            if (trace[i - 1U] == 'w') {
                has_programmed = true;
                continue;
            }
            memcpy(m.raw, initial, n);
            memcpy(m.used, initial_used, n / 8U);
            CHECK(run(&m, out, key, payload, length, IO_FAIL, i, false, &dummy_steps, &dummy_calls) == 0);
            if (trace[i - 1U] == 'p' && i < calls && trace[i] == 'w') {
                memcpy(m.raw, initial, n);
                memcpy(m.used, initial_used, n / 8U);
                CHECK(run(&m, out, key, payload, length, PROBE_OCCUPIED, i, false, &dummy_steps, &dummy_calls) == 0);
            }
            if (has_programmed && trace[i - 1U] == 'r') {
                memcpy(m.raw, initial, n);
                memcpy(m.used, initial_used, n / 8U);
                CHECK(run(&m, out, key, payload, length, READ_MISMATCH, i, false, &dummy_steps, &dummy_calls) == 0);
            }
        }
        for (unsigned i = 0U; i < steps; ++i) {
            memcpy(m.raw, initial, n);
            memcpy(m.used, initial_used, n / 8U);
            CHECK(run(&m, out, key, payload, length, CANCEL, i, false, &dummy_steps, &dummy_calls) == 0);
        }
    }
    if (strcmp(argv[3], "padding") == 0) {
        unsigned last_data = m.plan_count - 2U;
        CHECK(last_data > 0U && length % 8U != 0U);
        memcpy(m.raw, initial, n);
        memcpy(m.used, initial_used, n / 8U);
        CHECK(run(&m, out, key, payload, length, PADDING_BAD_OK, last_data, false, &dummy_steps, &dummy_calls) == 0);
    }
    printf("summary %u %u %u %u\n", steps, calls, max_read, max_probe);
    CHECK(fclose(f) == 0 && fclose(out) == 0);
    free(keys);
    free(initial);
    free(initial_used);
    free(m.raw);
    free(m.used);
    free(payload);
    free(plan);
    free(trace);
    return 0;
}
