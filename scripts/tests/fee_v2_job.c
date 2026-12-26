/**
 * @file fee_v2_job.c
 * @brief Host control of bounded FEE V2 scan jobs against stable media fixtures.
 * @details batch -> sync scan / incremental job -> compare result and map.
 *          faults -> fail each media callback / cancel each busy step.
 * @author binbina <qingbinjia@qq.com>
 * @date 2026-12-26
 */
#include "fee_v2_format.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE (1024U)
#define MAX_STEPS (10000000UL)
#define NONE (UINT32_MAX)
#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

typedef struct {
    const fee_v2_config_t *cfg;
    uint8_t *raw;
    uint8_t *occupied;
    uint8_t unavailable;
    uint8_t late_unknown;
    bool bounded;
    unsigned reads, probes, invalid, faults;
    unsigned max_read, max_probe;
    uint32_t fail_at;
} media_t;

static bool valid(media_t *m, uint8_t zone, uint16_t off, uint16_t length, bool probe)
{
    uint32_t span = m->cfg->zone_bytes;
    if (zone >= 3U || length == 0U || off > span || length > span - off) {
        ++m->invalid;
        return false;
    }
    if (probe && (off % 8U != 0U || length % 8U != 0U)) {
        ++m->invalid;
        return false;
    }
    if (m->bounded) {
        uint32_t addr = m->cfg->zone_offsets[zone] + off;
        unsigned limit = 64U;
        if (probe) {
            limit = PAGE;
        }
        if (length > limit || addr / PAGE != (addr + length - 1U) / PAGE) {
            ++m->invalid;
            return false;
        }
    }
    return true;
}

static bool read_cb(void *context, uint8_t zone, uint16_t off, uint8_t *dst, uint16_t length)
{
    media_t *m = context;
    ++m->reads;
    if (length > m->max_read) {
        m->max_read = length;
    }
    if (!valid(m, zone, off, length, false) || dst == NULL) {
        return false;
    }
    if ((m->unavailable & (1U << zone)) != 0U || m->reads + m->probes == m->fail_at) {
        ++m->faults;
        memset(dst, 0xa5, (size_t)length / 2U + 1U);
        return false;
    }
    memcpy(dst, m->raw + (size_t)zone*m->cfg->zone_bytes + off, length);
    return true;
}

static fee_v2_probe_t probe_cb(void *context, uint8_t zone, uint16_t off, uint16_t length)
{
    media_t *m = context;
    ++m->probes;
    if (length > m->max_probe) {
        m->max_probe = length;
    }
    if (!valid(m, zone, off, length, true)) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    if ((m->unavailable & (1U << zone)) != 0U || m->reads + m->probes == m->fail_at
 || (zone == m->late_unknown && (uint32_t)off + length > PAGE)) {
        ++m->faults;
        return FEE_V2_PROBE_UNKNOWN;
    }
    size_t base = (size_t)zone*m->cfg->zone_bytes;
    for (unsigned i = off; i < (unsigned)off + length; ++i) {
        if (m->raw[base + i] != 0xffU || m->occupied[base / 8U + i / 8U] != 0U) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    return FEE_V2_PROBE_BLANK;
}

static void reset(media_t *m, bool bounded, uint32_t fail_at)
{
    m->bounded = bounded;
    m->reads = m->probes = m->invalid = m->faults = 0U;
    m->max_read = m->max_probe = 0U;
    m->fail_at = fail_at;
}

#ifndef BASELINE_ONLY
static bool same_identity(const fee_v2_identity_t *a, const fee_v2_identity_t *b)
{
    return a->zone == b->zone && a->parent == b->parent && a->retire == b->retire
 && a->generation == b->generation && a->parent_generation == b->parent_generation
 && a->retire_generation == b->retire_generation;
}

static bool same_scan(const fee_v2_scan_t *a, const fee_v2_scan_t *b)
{
    if (a->state != b->state) {
        return false;
    }
    if (a->state == FEE_V2_ZONE_SEALED || a->state == FEE_V2_ZONE_PREPARED) {
        return same_identity(&a->header.identity, &b->header.identity)
 && a->header.checkpoint_count == b->header.checkpoint_count
 && a->header.checkpoint_digest == b->header.checkpoint_digest
 && a->entries == b->entries && a->data_end == b->data_end
 && a->closed_tail == b->closed_tail;
    }
    return true;
}

static bool same_mount(const fee_v2_mount_t *a, const fee_v2_mount_t *b)
{
    if (a->state != b->state || a->current != b->current || a->previous != b->previous
 || a->historical != b->historical || a->retire != b->retire) {
        return false;
    }
    for (unsigned i = 0; i < 3U; ++i) {
        if (!same_scan(&a->zones[i], &b->zones[i])) {
            return false;
        }
    }
    return true;
}

static bool same_map(const fee_v2_ref_t *a, const fee_v2_ref_t *b, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (a[i].data_offset != b[i].data_offset || a[i].slot_offset != b[i].slot_offset) {
            return false;
        }
    }
    return true;
}

static bool absent_map(const fee_v2_ref_t *map, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (map[i].data_offset != FEE_V2_ABSENT_OFFSET || map[i].slot_offset != FEE_V2_ABSENT_OFFSET) {
            return false;
        }
    }
    return true;
}

static int run_job(media_t *m, fee_v2_job_t *job, fee_v2_ref_t *map, bool is_mount, uint8_t zone,
    fee_v2_mount_t *mount, fee_v2_scan_t *scan, uint32_t fail_at, uint32_t cancel_at,
    uint32_t *steps_out)
{
    fee_v2_io_t io = {m, read_cb, probe_cb};
    unsigned count = m->cfg->key_count;
    uint32_t steps = 0U;
    uint32_t cancel_steps = 0U;
    unsigned cancel_io = 0U;
    bool cancelled = false;
    fee_v2_step_t status = FEE_V2_STEP_BUSY;
    reset(m, true, fail_at);
    memset(map, 0xa5, count*sizeof(*map));
    memset(mount, 0xa5, sizeof(*mount));
    memset(scan, 0xa5, sizeof(*scan));
    if (is_mount) {
        CHECK(fee_v2_mount_begin(job, m->cfg, &io, map, count, mount));
        CHECK(mount->current == FEE_V2_ABSENT_ZONE);
    } else {
        CHECK(fee_v2_scan_begin(job, m->cfg, &io, zone, map, count, scan));
        CHECK(scan->state == FEE_V2_ZONE_UNKNOWN);
    }
    CHECK(m->reads == 0U && m->probes == 0U);
    while (status == FEE_V2_STEP_BUSY) {
        unsigned before = m->reads + m->probes;
        if (steps == cancel_at && !cancelled) {
            CHECK(fee_v2_job_cancel(job));
            CHECK(m->reads + m->probes == before);
            cancel_io = before;
            cancelled = true;
        }
        status = fee_v2_job_step(job);
        ++steps;
        CHECK(steps < MAX_STEPS);
        CHECK(m->reads + m->probes - before <= 1U && m->invalid == 0U);
        if (cancelled) {
            ++cancel_steps;
            CHECK(m->reads + m->probes == cancel_io);
            CHECK(cancel_steps <= count + 8U);
            if (status == FEE_V2_STEP_BUSY) {
                /* Repeated cancellation must not restart bounded cleanup. */
                CHECK(fee_v2_job_cancel(job));
                CHECK(m->reads + m->probes == cancel_io);
            }
        }
        if (status == FEE_V2_STEP_BUSY) {
            if (is_mount) {
                CHECK(mount->current == FEE_V2_ABSENT_ZONE);
            } else {
                CHECK(scan->state == FEE_V2_ZONE_UNKNOWN);
            }
        }
    }
    if (cancelled) {
        CHECK(status == FEE_V2_STEP_CANCELLED);
        CHECK(absent_map(map, count));
        if (is_mount) {
            CHECK(mount->current == FEE_V2_ABSENT_ZONE);
        } else {
            CHECK(scan->state == FEE_V2_ZONE_UNKNOWN);
        }
    } else {
        CHECK(status == FEE_V2_STEP_DONE);
    }
    unsigned terminal = m->reads + m->probes;
    CHECK(fee_v2_job_step(job) == status);
    CHECK(!fee_v2_job_cancel(job));
    CHECK(fee_v2_job_step(job) == status);
    CHECK(m->reads + m->probes == terminal);
    *steps_out=steps;
    return 0;
}

static int fault_cancel(media_t *m, fee_v2_ref_t *map)
{
    fee_v2_job_t job = {0};
    fee_v2_mount_t mount;
    fee_v2_scan_t scan;
    uint32_t steps;
    uint32_t faults = 0U, cancels = 0U;
    fee_v2_io_t io = {m, read_cb, probe_cb};
    reset(m, true, NONE);
    CHECK(fee_v2_job_step(&job) == FEE_V2_STEP_INVALID);
    CHECK(!fee_v2_job_cancel(&job));
    CHECK(!fee_v2_mount_begin(&job, m->cfg, &io, map, m->cfg->key_count - 1U, &mount));
    CHECK(fee_v2_job_step(&job) == FEE_V2_STEP_INVALID);
    CHECK(!fee_v2_scan_begin(&job, m->cfg, &io, 3U, map, m->cfg->key_count, &scan));
    CHECK(fee_v2_job_step(&job) == FEE_V2_STEP_INVALID);
    CHECK(m->reads == 0U && m->probes == 0U);
    CHECK(fee_v2_mount_begin(&job, m->cfg, &io, map, m->cfg->key_count, &mount));
    uint8_t pending[sizeof(mount)];
    uint8_t other[sizeof(scan)];
    memcpy(pending, &mount, sizeof(mount));
    memset(&scan, 0xa5, sizeof(scan));
    memcpy(other, &scan, sizeof(scan));
    CHECK(!fee_v2_scan_begin(&job, m->cfg, &io, 2U, map, m->cfg->key_count, &scan));
    CHECK(!fee_v2_mount_begin(&job, m->cfg, &io, map, m->cfg->key_count, &mount));
    CHECK(memcmp(&mount, pending, sizeof(mount)) == 0 && memcmp(&scan, other, sizeof(scan)) == 0);
    CHECK(fee_v2_job_cancel(&job));
    while (fee_v2_job_step(&job) == FEE_V2_STEP_BUSY) {
        CHECK(m->reads == 0U && m->probes == 0U);
    }
    CHECK(fee_v2_job_step(&job) == FEE_V2_STEP_CANCELLED);
    CHECK(absent_map(map, m->cfg->key_count));
    CHECK(m->reads == 0U && m->probes == 0U);
    for (unsigned mode = 0U; mode < 2U; ++mode) {
        bool is_mount = mode == 0U;
        CHECK(run_job(m, &job, map, is_mount, 2U, &mount, &scan, NONE, NONE, &steps) == 0);
        if (is_mount) {
            CHECK(mount.current != FEE_V2_ABSENT_ZONE);
        } else {
            CHECK(scan.state == FEE_V2_ZONE_SEALED);
        }
        uint32_t calls = m->reads + m->probes;
        uint32_t total_steps = steps;
        for (uint32_t cut = 0U; cut < total_steps; ++cut) {
            CHECK(run_job(m, &job, map, is_mount, 2U, &mount, &scan, NONE, cut, &steps) == 0);
            ++cancels;
        }
        for (uint32_t call = 1U; call <= calls; ++call) {
            CHECK(run_job(m, &job, map, is_mount, 2U, &mount, &scan, call, NONE, &steps) == 0);
            CHECK(m->faults > 0U);
            if (is_mount) {
                CHECK(mount.current == FEE_V2_ABSENT_ZONE);
            } else {
                CHECK(scan.state == FEE_V2_ZONE_UNKNOWN);
            }
            CHECK(absent_map(map, m->cfg->key_count));
            ++faults;
        }
        CHECK(run_job(m, &job, map, is_mount, 2U, &mount, &scan, NONE, NONE, &steps) == 0);
        if (is_mount) {
            CHECK(mount.current != FEE_V2_ABSENT_ZONE);
        } else {
            CHECK(scan.state == FEE_V2_ZONE_SEALED);
        }
    }
    /* Valid API arguments but invalid geometry/keys: validation may yield
     * BUSY, but never performs I/O or publishes a result. */
    const fee_v2_config_t *good = m->cfg;
    fee_v2_config_t invalid = *good;
    invalid.zone_offsets[1] = invalid.zone_offsets[0];
    m->cfg = &invalid;
    reset(m, true, NONE);
    bool accepted = fee_v2_mount_begin(&job, &invalid, &io, map, invalid.key_count, &mount);
    fee_v2_step_t invalid_status = FEE_V2_STEP_INVALID;
    uint32_t validation_steps = 0U;
    if (accepted) {
        do {
            invalid_status = fee_v2_job_step(&job);
            ++validation_steps;
            CHECK(validation_steps < (uint32_t)invalid.key_count*3U + 64U);
            CHECK(mount.current == FEE_V2_ABSENT_ZONE && m->reads == 0U && m->probes == 0U);
        } while (invalid_status == FEE_V2_STEP_BUSY);
    }
    CHECK(invalid_status == FEE_V2_STEP_INVALID);
    CHECK(mount.current == FEE_V2_ABSENT_ZONE);
    CHECK(fee_v2_job_step(&job) == FEE_V2_STEP_INVALID);
    CHECK(m->reads == 0U && m->probes == 0U);
    m->cfg = good;
    printf("fault_cancel %u %u\n", (unsigned)faults, (unsigned)cancels);
    return 0;
}
#endif

static const char *mount_name(fee_v2_mount_state_t state)
{
    switch (state) {
    case FEE_V2_MOUNT_INVALID_CONFIG: return "invalid-config";
    case FEE_V2_MOUNT_UNKNOWN: return "unknown";
    case FEE_V2_MOUNT_VIRGIN: return "virgin";
    case FEE_V2_MOUNT_INCOMPLETE: return "incomplete";
    case FEE_V2_MOUNT_HISTORICAL_ONLY: return "historical-only";
    case FEE_V2_MOUNT_CURRENT: return "current";
    case FEE_V2_MOUNT_RETIRE_PENDING: return "retire-pending";
    case FEE_V2_MOUNT_PRECOMMIT_PENDING: return "precommit-pending";
    default: return "bad";
    }
}

static void print_results(unsigned row, const fee_v2_mount_t *result, const fee_v2_ref_t *map,
    const media_t *m)
{
    printf("mount %u %s %u %u %u %u", row, mount_name(result->state),
           (unsigned)result->current, (unsigned)result->previous,
           (unsigned)result->historical, (unsigned)result->retire);
    for (unsigned i = 0; i < 3U; ++i) {
        const fee_v2_scan_t *z = &result->zones[i];
        if (z->state == FEE_V2_ZONE_SEALED || z->state == FEE_V2_ZONE_PREPARED) {
            printf(" %u:%" PRIu64 ":%" PRIu64 ":%" PRIu64 ":%u:%u:%u:%u:%u",
                   (unsigned)z->state, z->header.identity.generation, z->header.identity.parent_generation,
                   z->header.identity.retire_generation, (unsigned)z->entries, (unsigned)z->data_end,
                   (unsigned)z->header.checkpoint_count, (unsigned)z->closed_tail,
                   (unsigned)z->header.checkpoint_digest);
        } else {
            printf(" %u", (unsigned)z->state);
        }
    }
    for (unsigned k = 0; k < m->cfg->key_count; ++k) {
        printf(" %u:%u", (unsigned)map[k].data_offset, (unsigned)map[k].slot_offset);
    }
    printf("\n");
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        return 2;
    }
    FILE *f = fopen(argv[2], "rb");
    uint8_t prefix[20], raw_key[4], controls[2];
    fee_v2_config_t cfg;
    media_t m = {0};
    fee_v2_io_t io = {&m, read_cb, probe_cb};
    uint32_t row = 0U;
    uint32_t max_steps = 0U;
    unsigned max_read = 0U, max_probe = 0U;
    CHECK(f != NULL);
    CHECK(fread(prefix, 1U, sizeof(prefix), f) == sizeof(prefix));
    cfg.layout_id = get32(prefix);
    cfg.zone_bytes = get16(prefix + 4);
    cfg.key_count = get16(prefix + 6);
    for (unsigned i = 0U; i < 3U; ++i) {
        cfg.zone_offsets[i] = get32(prefix + 8U + i*4U);
    }
    CHECK(cfg.key_count != 0U && cfg.zone_bytes != 0U);
    fee_v2_key_t *keys = malloc((size_t)cfg.key_count*sizeof(*keys));
    fee_v2_ref_t *sync = malloc((size_t)cfg.key_count*sizeof(*sync));
    fee_v2_ref_t *async = malloc((size_t)cfg.key_count*sizeof(*async));
    size_t raw_bytes = (size_t)cfg.zone_bytes*3U;
    m.raw = malloc(raw_bytes);
    m.occupied = malloc(raw_bytes / 8U);
    uint8_t *initial = malloc(raw_bytes);
    uint8_t *initial_occupied = malloc(raw_bytes / 8U);
    CHECK(keys && sync && async && m.raw && m.occupied && initial && initial_occupied);
    for (unsigned i = 0U; i < cfg.key_count; ++i) {
        CHECK(fread(raw_key, 1U, sizeof(raw_key), f) == sizeof(raw_key));
        keys[i].key = get16(raw_key);
        keys[i].length = get16(raw_key + 2);
    }
    cfg.keys = keys;
    m.cfg = &cfg;
#ifndef BASELINE_ONLY
    fee_v2_job_t job = {0};
#endif
    for (; ; ) {
        size_t n = fread(m.raw, 1U, raw_bytes, f);
        if (n == 0U && feof(f)) {
            break;
        }
        CHECK(n == raw_bytes);
        CHECK(fread(m.occupied, 1U, raw_bytes / 8U, f) == raw_bytes / 8U);
        CHECK(fread(controls, 1U, sizeof(controls), f) == sizeof(controls));
        m.unavailable = controls[0];
        m.late_unknown = controls[1];
        memcpy(initial, m.raw, raw_bytes);
        memcpy(initial_occupied, m.occupied, raw_bytes / 8U);
#ifndef BASELINE_ONLY
        if (strcmp(argv[1], "faults") == 0) {
            CHECK(fault_cancel(&m, async) == 0);
            CHECK(memcmp(initial, m.raw, raw_bytes) == 0);
            CHECK(memcmp(initial_occupied, m.occupied, raw_bytes / 8U) == 0);
            ++row;
            continue;
        }
#endif
        fee_v2_mount_t sync_mount, async_mount;
        fee_v2_scan_t sync_scan, async_scan;
        reset(&m, false, NONE);
        CHECK(fee_v2_mount(&cfg, &io, sync, cfg.key_count, &sync_mount));
        CHECK(m.invalid == 0U);
#ifndef BASELINE_ONLY
        uint32_t steps;
        CHECK(run_job(&m, &job, async, true, 0U, &async_mount, &async_scan, NONE, NONE, &steps) == 0);
        CHECK(same_mount(&sync_mount, &async_mount));
        CHECK(same_map(sync, async, cfg.key_count));
        if (steps > max_steps) {
            max_steps = steps;
        }
        if (m.max_read > max_read) {
            max_read = m.max_read;
        }
        if (m.max_probe > max_probe) {
            max_probe = m.max_probe;
        }
        print_results(row, &async_mount, async, &m);
        for (uint8_t zone = 0U; zone < 3U; ++zone) {
            reset(&m, false, NONE);
            CHECK(fee_v2_scan_zone(&cfg, &io, zone, sync, cfg.key_count, &sync_scan));
            CHECK(m.invalid == 0U);
            CHECK(run_job(&m, &job, async, false, zone, &async_mount, &async_scan, NONE, NONE, &steps) == 0);
            CHECK(same_scan(&sync_scan, &async_scan));
            CHECK(same_map(sync, async, cfg.key_count));
            if (steps > max_steps) {
                max_steps = steps;
            }
            if (m.max_read > max_read) {
                max_read = m.max_read;
            }
            if (m.max_probe > max_probe) {
                max_probe = m.max_probe;
            }
        }
#else
        (void)async_mount;
        (void)sync_scan;
        (void)async_scan;
        print_results(row, &sync_mount, sync, &m);
#endif
        CHECK(memcmp(initial, m.raw, raw_bytes) == 0);
        CHECK(memcmp(initial_occupied, m.occupied, raw_bytes / 8U) == 0);
        ++row;
    }
    printf("summary %u %" PRIu32 " %u %u\n", (unsigned)row, max_steps, max_read, max_probe);
    CHECK(fclose(f) == 0);
    free(keys);
    free(sync);
    free(async);
    free(m.raw);
    free(m.occupied);
    free(initial);
    free(initial_occupied);
    return 0;
}
