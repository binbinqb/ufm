/**
 * @file    fee_gc_media.c
 * @brief   Run production FEE on a byte-persistent, phrase-programmed Host medium.
 * @author  binbina <qingbinjia@qq.com>
 */
/* One process makes a mature source, one migrates or interrupts it, and new
 * processes mount only the resulting bytes. No FEE pointer crosses a restart.
 * main -> seed / observe; Fee_MainFunction -> program / erase / fetch / probe.
 * cut -> file_image -> process exit before the interrupted FEE call returns. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fee.h"
#ifdef NDEBUG
#error FEE GC checks require assertions
#endif

#define BASE (0x10010000UL) /**< Host-only V1 physical address. */
#ifdef GC_TEST_LARGE
#define PAGES_PER_REGION (70U) /**< Synthetic multi-page FEE layout, not the EVB. */
#define CACHE_BYTES (65536U)   /**< Includes the padding byte for a UINT16_MAX key. */
#else
#define PAGES_PER_REGION (1U)
#define CACHE_BYTES (896U)
#endif
#define PAGE (PAGES_PER_REGION * FEE_SECTION_LENGTH) /**< Bytes per logical FEE region. */
#define KEYS (5U) /**< Independent FEE keys; no synthetic NVM layer. */
static uint8_t media[2U * PAGE], scratch[CACHE_BYTES], data[CACHE_BYTES];
static const uint8_t expected[] = {0x41, 0x58, 0xff};
static Fee_BlockConfigType cfg[KEYS] = {{16, 16}, {17, 24}, {18, 8}, {19, 16}, {20, 848}};
static Fee_BlockInfoType key_info[KEYS];
static const Fee_BlockType keys[KEYS] = {
    {cfg, &key_info[0]}, {cfg+1, &key_info[1]}, {cfg+2, &key_info[2]},
    {cfg+3, &key_info[3]}, {cfg+4, &key_info[4]}
};
static Fee_SectorInfoType si[2];
static const Fee_SectorConfigType sec[] = {
    {(void *)BASE,(void *)(BASE+PAGE), PAGES_PER_REGION, &si[0]},
    {(void *)(BASE+PAGE),(void *)(BASE+2U*PAGE), PAGES_PER_REGION, &si[1]}
};
static const Fee_SectorType layout = {2, sec, KEYS, keys};
static Fee_JobControlBlockType sysjob, userjob, job;
static Fee_JobsType jobs = {false, &userjob, &sysjob};
static Fee_GcRuntimeType gc;
static Fee_RunTimeType rt = {.jobs=&jobs,.job=&job,.gcRuntime=&gc};
static unsigned event, erase_src, programs, peak, tick_ops, mixed, caught;
static unsigned selected;
static const char *fault="none", *snapshot;
static int saved_addr[3];


/** @brief True for the one fault selected by the Host process. */
static bool matches(const char *mode)
{
    return strcmp(fault, mode) == 0;
}

/** @brief Translate a V1 address, rejecting any command outside the two fake sectors. */
static size_t off(Fee_AddressType addr, uint32_t n)
{
    const uintptr_t raw = (uintptr_t)addr;
    assert(raw >= BASE && raw < BASE + sizeof(media));
    assert(n <= BASE + sizeof(media) - raw);
    return raw - BASE;
}
static uint8_t crc8(void *p, uint32_t n)
{
    uint8_t crc = 0xffU;
    const uint8_t *bytes = p;
    while (n-- != 0U) {
        crc ^= *bytes++;
        for (unsigned bit = 0; bit < 8U; ++bit) {
            if (crc & 0x80U) {
                crc = (uint8_t)((crc << 1) ^ 0x1dU);
            } else {
                crc <<= 1;
            }
        }
    }
    return crc ^ 0xffU;
}
static void file_image(const char *path, bool write)
{
    FILE *f;
    if (write) {
        f = fopen(path, "wb");
        assert(f && fwrite(media, 1, sizeof(media), f) == sizeof(media));
    } else {
        f = fopen(path, "rb");
        assert(f && fread(media, 1, sizeof(media), f) == sizeof(media));
        assert(fgetc(f) == EOF);
    }
    assert(!fclose(f));
}
static Fls_StateType probe(Fee_AddressType addr, uint32_t n)
{
    const size_t pos = off(addr, n);
    ++tick_ops;
    for (unsigned i = 0; i < n; ++i) {
        if (media[pos + i] != 0xffU) {
            return FLS_STATE_NOT_WRITABLE;
        }
    }
    return FLS_STATE_OK;
}
static Fls_StateType fetch(Fee_AddressType addr, uint8_t *dst, uint32_t n)
{
    const size_t pos = off(addr, n);
    ++tick_ops;
    if (selected && matches("end-read") && pos == 2U * PAGE - 64U && n == 64U && media[pos + 16] == 0x5aU) {
        ++caught;
        return FLS_STATE_READ_BACK_FAIL;
    }
    if (selected && matches("verify-io") && pos == PAGE + 64U && media[2U*PAGE-48U] == 0x5a) {
        ++caught;
        return FLS_STATE_ECC_ERROR;
    }
    memcpy(dst, media+pos, n);
    return FLS_STATE_OK;
}
/** @brief Stop the process at the selected command boundary; retain bytes, never live RAM. */
static void cut(void)
{
    file_image(snapshot, true);
    fflush(stdout);
    exit(23);
}
static void mutate(size_t pos, const uint8_t *src, uint32_t n)
{
    for (unsigned i = 0; i < n; ++i) {
        assert((media[pos + i] & src[i]) == src[i]);
        media[pos + i] &= src[i];
    }
}
static Fls_StateType program(Fee_AddressType addr, uint8_t *src, uint32_t n)
{
    const size_t pos = off(addr, n);
    assert(n > 0U && n % 8U == 0U && pos % 8U == 0U);
    ++tick_ops;
    ++event;
    ++programs;
    if (selected && matches("trace")) {
        printf("W %u %zu %u\n", event, pos, n);
    }
    if (event == selected) {
        if (matches("before")) {
            cut();
        }
        if (matches("partial")) {
            mutate(pos, src, n / 2U);
            cut();
        }
        if (matches("fail")) {
            ++caught;
            return FLS_STATE_PROGRAM_FAIL;
        }
    }
    if (selected && matches("missing") && pos == 2U * PAGE - 96U) {
        ++caught;
        return FLS_STATE_OK;
    }
    uint8_t changed[FEE_BLOCK_HEAD_INFO_SIZE];
    if (selected && pos == 2U * PAGE - 96U && (matches("wrong-key") || matches("bad-address"))) {
        assert(n == sizeof(changed));
        memcpy(changed, src, n);
        if (matches("wrong-key")) {
            changed[4] = 19;
        } else {
            changed[8] ^= 8U;
        }
        changed[12] = crc8(changed, 12);
        src = changed;
        ++caught;
    }
    mutate(pos, src, n);
    if (selected && matches("bad-data") && pos == PAGE + 64U) {
        media[pos] &= 0xfeU;
        ++caught;
    }
    if (selected && matches("extra") && pos == 2U * PAGE - 48U) {
        size_t extra = 2U * PAGE - 128U;
        memcpy(changed, media + extra + 16U, sizeof(changed));
        changed[4] = 19;
        uint32_t physical = (uint32_t)(BASE + PAGE + 64U + 48U);
        memcpy(changed + 8, &physical, 4);
        changed[12] = crc8(changed, 12);
        mutate(extra, changed, sizeof(changed));
        ++caught;
    }
    if (event == selected && matches("after")) {
        cut();
    }
    return FLS_STATE_OK;
}
static Fls_StateType erase(Fee_AddressType addr)
{
    const size_t pos = off(addr, FEE_SECTION_LENGTH);
    assert(pos % FEE_SECTION_LENGTH == 0U);
    ++tick_ops;
    ++event;
    if (pos == 0U) {
        ++erase_src;
    }
    if (selected && matches("trace")) {
        printf("E %u %zu\n", event, pos);
    }
    if (event == selected) {
        if (matches("before")) {
            cut();
        }
        if (matches("partial")) {
            memset(media + pos, 255, FEE_SECTION_LENGTH / 2U);
            cut();
        }
        if (matches("partial-tail")) {
            memset(media + pos + FEE_SECTION_LENGTH / 2U, 255, FEE_SECTION_LENGTH / 2U);
            cut();
        }
        if (matches("fail")) {
            ++caught;
            return FLS_STATE_ERASE_FAIL;
        }
    }
    if (selected && matches("erase-lied") && pos == 0) {
        memset(media+16, 255, 8); /* leaves both EN markers; the check must fail before target EN */
        ++caught;
        return FLS_STATE_OK;
    }
    memset(media+pos, 255, FEE_SECTION_LENGTH);
    if (event == selected && matches("after")) {
        cut();
    }
    return FLS_STATE_OK;
}
static const Fee_MethodType methods={program, fetch, erase, probe, crc8};
static const FeeType dev={&layout, &methods, &rt, scratch};
static void step(void)
{
    tick_ops = 0;
    Fee_MainFunction(&dev);
    if (tick_ops > peak) {
        peak = tick_ops;
    }
    if (!selected || erase_src || Fee_GetStatus(&dev) != FEE_STATUS_GC) {
        return;
    }
    for (unsigned i = 0; i < 3U; ++i) {
        if (key_info[i].phyAddr == NULL || off(key_info[i].phyAddr, 1) != (size_t)saved_addr[i]) {
            ++mixed;
        }
    }
}
static void settle(void)
{
    for (unsigned i = 0U; i < 500U + 64U * PAGES_PER_REGION; ++i) {
        step();
        if (Fee_GetStatus(&dev) == FEE_STATUS_ERROR) {
            break;
        }
        if (Fee_GetStatus(&dev) == FEE_STATUS_IDLE && !Fee_QuerySysJobIsLock(&jobs) &&
            !Fee_QueryUserJobIsLock(&jobs)) {
            break;
        }
    }
    assert(Fee_GetStatus(&dev)==FEE_STATUS_IDLE || Fee_GetStatus(&dev)==FEE_STATUS_ERROR);
}
static void mount(void)
{
    Fee_Configure(&dev);
    settle();
}
static void put(unsigned key, uint8_t value)
{
    memset(data, value, cfg[key].dataSize);
    assert(Fee_Write(&dev, cfg[key].number, data, NULL)==FEE_RETURN_OK);settle();
    assert(Fee_GetJobResult(&dev)==FEE_JOB_RESULT_OK);
}
static void seed(const char *path)
{
    memset(media, 255, sizeof(media));
    mount();
    put(0, 0x21);
    put(1, 0x22);
    put(2, expected[2]);
    put(1, expected[1]);
    do {
        put(0, expected[0]);
    } while (Fee_CheckRemSpace(&sec[0], keys));
    file_image(path, true);
}
/** @brief Reject false publication: a returned key must match every expected byte. */
static void observe(void)
{
    printf("RESULT status=%d writes=%u erases=%u", Fee_GetStatus(&dev), programs, erase_src);
    for (unsigned i = 0; i < KEYS; ++i) {
        memset(data, 0x7e, sizeof data);
        int ret=Fee_Read(&dev, cfg[i].number, 0, data, NULL);
        int state=-1;
        if (ret == FEE_RETURN_OK) {
            settle();
            state = Fee_GetJobResult(&dev);
        }
        printf(" k%u=%d:%02x", i, state, data[0]);
        if (state == FEE_JOB_RESULT_OK || state == FEE_JOB_RESULT_RECOVERED) {
            assert(i<3U);
            for (unsigned j = 0; j < cfg[i].dataSize; ++j) {
                assert(data[j] == expected[i]);
            }
        } else {
            for (unsigned j = 0; j < cfg[i].dataSize; ++j) {
                assert(data[j] == 0x7e);
            }
        }
    }
    printf(" peak=%u\n", peak);
}
#ifdef GC_TEST_LARGE
/** @brief Prove the 16-bit logical maximum remains 65536 bytes after phrase alignment. */
static void large_case(const char *mode, const char *path)
{
    cfg[4].dataSize = UINT16_MAX;
    if (strcmp(mode, "large-write") == 0) {
        memset(media, 0xff, sizeof(media));
        mount();
        put(4U, 0xa5U);
        do {
            put(0U, 0x41U);
        } while (Fee_CheckRemSpace(&sec[0], &keys[0]));
        assert(Fee_Write(&dev, cfg[0].number, data, NULL) == FEE_RETURN_NOT_OK);
        settle();
        assert(rt.activeSector == &sec[1] && Fee_GetStatus(&dev) == FEE_STATUS_IDLE);
        file_image(path, true);
    } else {
        file_image(path, false);
        mount();
        assert(programs == 0U && erase_src == 0U);
    }
    memset(data, 0x7e, sizeof(data));
    assert(Fee_Read(&dev, cfg[4].number, 0U, data, NULL) == FEE_RETURN_OK);
    settle();
    assert(Fee_GetJobResult(&dev) == FEE_JOB_RESULT_OK);
    for (uint32_t byte = 0U; byte < UINT16_MAX; ++byte) {
        assert(data[byte] == 0xa5U);
    }
    assert(data[UINT16_MAX] == 0U); /* The caller supplied one aligned padding byte. */
}
#endif

int main(int argc, char **v)
{
    assert(argc >= 3);
#ifdef GC_TEST_LARGE
    large_case(v[1], v[2]);
    return 0;
#endif
    if (strcmp(v[1], "seed") == 0) {
        seed(v[2]);
        return 0;
    }
    file_image(v[2], false);
    mount();
    if (strcmp(v[1], "cold") == 0) {
        observe();
        if (argc > 3) {
            file_image(v[3], true);
        }
        return 0;
    }
    assert(argc==6 && Fee_GetStatus(&dev)==FEE_STATUS_IDLE);
    for (unsigned i = 0; i < 3U; ++i) {
        saved_addr[i] = (int)off(key_info[i].phyAddr, 1);
    }
    fault = v[3];
    selected = (unsigned)strtoul(v[4], NULL, 10);
    snapshot = v[5];
    event = erase_src = programs = peak = mixed = 0;
    unsigned which=0, tries=1;
    if (matches("full") || matches("tight-full") || matches("max-full") || matches("tight-fit")) {
        which = 4;
        if (matches("tight-fit")) {
            cfg[which].dataSize = 752U; /* Last admissible phrase given the V1 reservation. */
        } else {
            tries = 3;
            if (matches("tight-full")) {
                cfg[which].dataSize = 760U;
            } else if (matches("max-full")) {
                cfg[which].dataSize = UINT16_MAX;
            }
        }
    }
    for (unsigned i = 0; i < tries; ++i) {
        assert(Fee_Write(&dev, cfg[which].number, data, NULL) == FEE_RETURN_NOT_OK);
        if (matches("gate")) {
            /* No Fee_MainFunction has run since queueing GC. The public status
             * must agree with the closed jobs gate even in this foreground window. */
            assert(event == 0U && !jobs.accept);
            assert(Fee_Read(&dev, cfg[0].number, 0, data, NULL) == FEE_RETURN_NOT_OK);
            assert(Fee_GetStatus(&dev) == FEE_STATUS_GC);
        } else if (tries > 1U) {
            assert(Fee_GetStatus(&dev) == FEE_STATUS_IDLE && jobs.accept);
        }
        settle();
    }
    file_image(snapshot, true);
    printf("GC writes=%u source_erase=%u mixed=%u events=%u caught=%u peak=%u result=%d\n",
           programs, erase_src, mixed, event, caught, peak, Fee_GetJobResult(&dev));
    if (matches("tight-fit")) {
        assert(Fee_Write(&dev, cfg[which].number, data, NULL) == FEE_RETURN_OK);
        settle();
        assert(Fee_GetJobResult(&dev) == FEE_JOB_RESULT_OK);
    }
    if (caught && !erase_src) {
        /* The foreground owner knows it has not issued a source erase. */
        unsigned saved_programs = programs;
        observe();
        assert(Fee_Write(&dev, cfg[0].number, data, NULL) == FEE_RETURN_NOT_OK);
        settle();
        assert(programs == saved_programs && erase_src == 0U);
    }
    return 0;
}
