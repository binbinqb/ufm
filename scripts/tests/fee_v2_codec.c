/**
 * @file fee_v2_codec.c
 * @brief Host harness for the private FEE2 serializer and read-only scanner.
 * @author binbina <qingbinjia@qq.com>
 */
#include "fee_v2_format.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE_BYTES (1024U)
#define ZONE_COUNT (3U)
#define PHRASES    (PAGE_BYTES / 8U)
#define KEY_LIMIT  (32U)
#define NO_FAILURE (255U)

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

typedef struct {
    uint8_t bytes[ZONE_COUNT][PAGE_BYTES];
    uint8_t occupied[ZONE_COUNT][PHRASES];
    uint8_t unavailable;
    uint8_t read_fault;
    uint8_t probe_fault;
    unsigned reads;
    unsigned probes;
    unsigned invalid;
    unsigned fault_hits;
} fixture_t;

static bool in_range(fixture_t *f, uint8_t zone, uint16_t offset, uint16_t length)
{
    if (zone >= ZONE_COUNT || length == 0U || offset > PAGE_BYTES
            || length > PAGE_BYTES - offset) {
        ++f->invalid;
        return false;
    }
    return true;
}

static bool fixture_read(void *context, uint8_t zone, uint16_t offset, uint8_t *dst, uint16_t length)
{
    fixture_t *f = context;
    ++f->reads;
    if (!in_range(f, zone, offset, length) || dst == NULL) {
        return false;
    }
    if ((f->unavailable & (1U << zone)) != 0U || zone == f->read_fault
            || (f->read_fault == 0x40U + zone && offset >= 64U && offset < 944U)) {
        ++f->fault_hits;
        memset(dst, 0xa5, (size_t)length / 2U + 1U);
        return false;
    }
    memcpy(dst, &f->bytes[zone][offset], length);
    return true;
}

static fee_v2_probe_t fixture_probe(void *context, uint8_t zone, uint16_t offset, uint16_t length)
{
    fixture_t *f = context;
    unsigned end = (unsigned)offset + length;
    ++f->probes;
    if (!in_range(f, zone, offset, length)) {
        return FEE_V2_PROBE_UNKNOWN;
    }
    if (offset % 8U != 0U || length % 8U != 0U) {
        ++f->invalid;
        return FEE_V2_PROBE_UNKNOWN;
    }
    if ((f->unavailable & (1U << zone)) != 0U || zone == f->probe_fault
            || (f->probe_fault == 0x40U + zone && offset >= 64U && end <= 960U && length >= 32U)) {
        ++f->fault_hits;
        return FEE_V2_PROBE_UNKNOWN;
    }
    if (f->probe_fault == 0x80U + zone && offset >= 64U && end <= 960U && length >= 32U) {
        ++f->fault_hits;
        return (fee_v2_probe_t)255U;
    }
    for (unsigned i = offset; i < end; ++i) {
        if (f->bytes[zone][i] != 0xffU || f->occupied[zone][i / 8U] != 0U) {
            return FEE_V2_PROBE_OCCUPIED;
        }
    }
    return FEE_V2_PROBE_BLANK;
}

static void print_bytes(const uint8_t *bytes, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        printf("%02x", (unsigned)bytes[i]);
    }
}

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
    default: return "bad-state";
    }
}

static const char *zone_name(fee_v2_zone_state_t state)
{
    switch (state) {
    case FEE_V2_ZONE_UNKNOWN: return "unknown";
    case FEE_V2_ZONE_BLANK: return "blank";
    case FEE_V2_ZONE_PREPARED: return "prepared";
    case FEE_V2_ZONE_SEALED: return "sealed";
    default: return "bad-state";
    }
}

static int golden(void)
{
    static const fee_v2_key_t keys[] = {{0x10U, 17U}, {0x20U, 8U}};
    static const uint8_t payload[17] = {0x12U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U,
                                       0U, 0U, 0U, 0U, 0U, 0U, 0U, 0x16U};
    static const uint8_t *const values[] = {payload, NULL};
    fee_v2_config_t config = {0x02000001U, {0U, 1024U, 2048U}, PAGE_BYTES, 2U, keys};
    fee_v2_header_t header = {{2U, 1U, 0U, 3U, 2U, 1U}, 1U, 0U};
    fee_v2_header_t decoded;
    uint8_t bytes[64], record[16], changed[64];
    uint32_t fingerprint;
    unsigned rejected = 0U;
    CHECK(fee_v2_crc32((const uint8_t *)"123456789", 9U) == UINT32_C(0xcbf43926));
    CHECK(fee_v2_config_validate(&config, &fingerprint));
    CHECK(fee_v2_checkpoint_digest(&config, values, &header.checkpoint_digest));
    CHECK(fee_v2_encode_header(&config, &header, bytes));
    CHECK(fee_v2_decode_header(&config, 2U, bytes, &decoded) == FEE_V2_HEADER_SEALED);
    CHECK(decoded.identity.zone == 2U && decoded.identity.parent == 1U && decoded.identity.retire == 0U);
    CHECK(decoded.identity.generation == 3U && decoded.identity.parent_generation == 2U
          && decoded.identity.retire_generation == 1U);
    CHECK(decoded.checkpoint_count == 1U && decoded.checkpoint_digest == header.checkpoint_digest);
    CHECK(fee_v2_encode_record(&config, &header.identity, 944U, 0x10U, 64U, payload, 17U, record));
    printf("cfg=%08" PRIx32 " digest=%08" PRIx32 " header=", fingerprint, header.checkpoint_digest);
    print_bytes(bytes, sizeof(bytes));
    printf(" record=");
    print_bytes(record, sizeof(record));
    printf("\n");
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        memcpy(changed, bytes, sizeof(changed));
        changed[i] ^= 1U;
        CHECK(fee_v2_decode_header(&config, 2U, changed, &decoded) != FEE_V2_HEADER_SEALED);
        ++rejected;
    }
    memcpy(changed, bytes, sizeof(changed));
    memset(&changed[56], 0xff, 8U);
    CHECK(fee_v2_decode_header(&config, 2U, changed, &decoded) == FEE_V2_HEADER_PREPARED);
    CHECK(fee_v2_decode_header(&config, 1U, bytes, &decoded) == FEE_V2_HEADER_INVALID);
    CHECK(!fee_v2_encode_record(&config, &header.identity, 943U, 0x10U, 64U, payload, 17U, record));
    CHECK(!fee_v2_encode_record(&config, &header.identity, 960U, 0x10U, 64U, payload, 17U, record));
    CHECK(!fee_v2_encode_record(&config, &header.identity, 944U, 0x10U, 63U, payload, 17U, record));
    CHECK(!fee_v2_encode_record(&config, &header.identity, 944U, 0x10U, 65U, payload, 17U, record));
    CHECK(!fee_v2_encode_record(&config, &header.identity, 944U, 0x10U, 936U, payload, 17U, record));
    CHECK(!fee_v2_encode_record(&config, &header.identity, 944U, 0x10U, 64U, payload, 16U, record));
    CHECK(!fee_v2_encode_record(&config, &header.identity, 944U, 0x99U, 64U, payload, 17U, record));
    printf("header_mutations=%u record_encoder_rejects=7\n", rejected);
    return 0;
}

static bool rejected_no_io(const fee_v2_config_t *cfg, const fee_v2_io_t *io)
{
    fixture_t *f = io->context;
    fee_v2_mount_t result;
    fee_v2_scan_t scanned;
    fee_v2_ref_t refs[2];
    uint32_t fingerprint;
    memset(refs, 0xa5, sizeof(refs));
    return !fee_v2_config_validate(cfg, &fingerprint)
           && !fee_v2_mount(cfg, io, refs, 2U, &result)
           && result.current == FEE_V2_ABSENT_ZONE
           && refs[0].data_offset == FEE_V2_ABSENT_OFFSET
           && refs[0].slot_offset == FEE_V2_ABSENT_OFFSET
           && refs[1].data_offset == FEE_V2_ABSENT_OFFSET
           && refs[1].slot_offset == FEE_V2_ABSENT_OFFSET
           && !fee_v2_scan_zone(cfg, io, 0U, refs, 2U, &scanned)
           && f->reads == 0U && f->probes == 0U;
}

static int config_checks(void)
{
    fee_v2_key_t keys[] = {{1U, 416U}, {2U, 8U}};
    fee_v2_config_t cfg = {0x02000001U, {0U, 1024U, 2048U}, PAGE_BYTES, 1U, keys};
    uint32_t fingerprint;
    fixture_t fixture = {0};
    fee_v2_io_t io = {&fixture, fixture_read, fixture_probe};
    fee_v2_ref_t refs[2];
    fee_v2_mount_t result;
    CHECK(fee_v2_config_validate(&cfg, &fingerprint)); /* exactly 864 B including pending */
    keys[0].length = 417U;
    CHECK(rejected_no_io(&cfg, &io));
    keys[0].length = 0U;
    CHECK(rejected_no_io(&cfg, &io));
    keys[0].length = 8U;
    cfg.key_count = 0U;
    CHECK(rejected_no_io(&cfg, &io));
    cfg.key_count = 2U;
    keys[1].key = keys[0].key;
    CHECK(rejected_no_io(&cfg, &io));
    keys[0].key = 3U; keys[1].key = 2U;
    CHECK(rejected_no_io(&cfg, &io));
    keys[0].key = 1U;
    cfg.keys = NULL;
    CHECK(rejected_no_io(&cfg, &io));
    cfg.keys = keys;
    cfg.zone_bytes = 1023U;
    CHECK(rejected_no_io(&cfg, &io));
    cfg.zone_bytes = PAGE_BYTES;
    cfg.zone_offsets[1] = 1025U;
    CHECK(rejected_no_io(&cfg, &io));
    cfg.zone_offsets[1] = 0U;
    CHECK(rejected_no_io(&cfg, &io));
    cfg.zone_offsets[1] = UINT32_MAX;
    CHECK(rejected_no_io(&cfg, &io));
    cfg.zone_offsets[1] = 1024U;
    CHECK(fee_v2_config_validate(&cfg, &fingerprint));
    memset(refs, 0xa5, sizeof(refs));
    CHECK(!fee_v2_mount(&cfg, &io, refs, 1U, &result));
    CHECK(refs[0].data_offset == FEE_V2_ABSENT_OFFSET && refs[0].slot_offset == FEE_V2_ABSENT_OFFSET);
    CHECK(refs[1].data_offset == UINT16_C(0xa5a5) && refs[1].slot_offset == UINT16_C(0xa5a5));
    CHECK(!fee_v2_mount(&cfg, &io, NULL, 2U, &result));
    CHECK(!fee_v2_mount(&cfg, &io, refs, 2U, NULL));
    CHECK(!fee_v2_mount(&cfg, NULL, refs, 2U, &result));
    io.read = NULL;
    CHECK(!fee_v2_mount(&cfg, &io, refs, 2U, &result));
    io.read = fixture_read;
    io.probe = NULL;
    CHECK(!fee_v2_mount(&cfg, &io, refs, 2U, &result));
    CHECK(fixture.reads == 0U && fixture.probes == 0U);
    printf("config_rejects=10 invalid_api_rejects=6 callbacks=0\n");
    return 0;
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int batch(const char *filename)
{
    FILE *file = fopen(filename, "rb");
    uint8_t prefix[6], raw_keys[4];
    fee_v2_key_t keys[KEY_LIMIT];
    fee_v2_ref_t refs[KEY_LIMIT];
    fee_v2_config_t cfg = {0U, {0U, 1024U, 2048U}, PAGE_BYTES, 0U, keys};
    fixture_t fixture;
    uint8_t old_bytes[ZONE_COUNT][PAGE_BYTES];
    uint8_t old_occupied[ZONE_COUNT][PHRASES];
    unsigned row = 0U;
    CHECK(file != NULL);
    CHECK(fread(prefix, 1U, sizeof(prefix), file) == sizeof(prefix));
    cfg.layout_id = get32(prefix);
    cfg.key_count = get16(prefix+4);
    CHECK(cfg.key_count > 0U && cfg.key_count <= KEY_LIMIT);
    for (unsigned i = 0; i < cfg.key_count; ++i) {
        CHECK(fread(raw_keys, 1U, sizeof(raw_keys), file) == sizeof(raw_keys));
        keys[i].key = get16(raw_keys);
        keys[i].length = get16(raw_keys+2);
    }
    for (;;) {
        uint8_t controls[3];
        fee_v2_mount_t result;
        fee_v2_io_t io = {&fixture, fixture_read, fixture_probe};
        size_t read_size;
        bool ok;
        memset(&fixture, 0, sizeof(fixture));
        read_size = fread(fixture.bytes, 1U, sizeof(fixture.bytes), file);
        if (read_size == 0U && feof(file)) {
            break;
        }
        CHECK(read_size == sizeof(fixture.bytes));
        CHECK(fread(fixture.occupied, 1U, sizeof(fixture.occupied), file) == sizeof(fixture.occupied));
        CHECK(fread(controls, 1U, sizeof(controls), file) == sizeof(controls));
        fixture.unavailable = controls[0];
        fixture.read_fault = controls[1];
        fixture.probe_fault = controls[2];
        memcpy(old_bytes, fixture.bytes, sizeof(old_bytes));
        memcpy(old_occupied, fixture.occupied, sizeof(old_occupied));
        memset(refs, 0xa5, sizeof(refs));
        memset(&result, 0xa5, sizeof(result));
        ok = fee_v2_mount(&cfg, &io, refs, cfg.key_count, &result);
        CHECK(memcmp(old_bytes, fixture.bytes, sizeof(old_bytes)) == 0);
        CHECK(memcmp(old_occupied, fixture.occupied, sizeof(old_occupied)) == 0);
        CHECK(fixture.invalid == 0U);
        CHECK(ok);
        printf("%u %s %u %u %u %u", row, mount_name(result.state),
               (unsigned)result.current, (unsigned)result.previous,
               (unsigned)result.historical, (unsigned)result.retire);
        for (unsigned i = 0; i < ZONE_COUNT; ++i) {
            printf(" %s", zone_name(result.zones[i].state));
        }
        for (unsigned i = 0; i < cfg.key_count; ++i) {
            if (refs[i].data_offset == FEE_V2_ABSENT_OFFSET) {
                CHECK(refs[i].slot_offset == FEE_V2_ABSENT_OFFSET);
                printf(" -");
            } else {
                CHECK(result.current < ZONE_COUNT);
                CHECK(refs[i].data_offset < PAGE_BYTES && keys[i].length <= PAGE_BYTES - refs[i].data_offset);
                CHECK(refs[i].slot_offset < PAGE_BYTES && refs[i].slot_offset % 16U == 0U);
                printf(" %u:%u:", (unsigned)refs[i].data_offset, (unsigned)refs[i].slot_offset);
                print_bytes(&fixture.bytes[result.current][refs[i].data_offset], keys[i].length);
            }
        }
        printf(" %u %u %u\n", fixture.reads, fixture.probes, fixture.fault_hits);
        ++row;
    }
    CHECK(fclose(file) == 0);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "golden") == 0) {
        return golden();
    }
    if (argc == 2 && strcmp(argv[1], "config") == 0) {
        return config_checks();
    }
    if (argc == 3 && strcmp(argv[1], "batch") == 0) {
        return batch(argv[2]);
    }
    return 2;
}
