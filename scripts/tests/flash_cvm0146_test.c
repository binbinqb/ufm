/**
 * @file    flash_cvm0146_test.c
 * @brief   Exercise the real checked UFM driver and historical SDK with a host FTFC model.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-23
 */
/* main selects one case per process. host_launch records actual FCCOB writes;
 * run_medium supplies the simulated medium, not the production result decoder. */
#define _GNU_SOURCE
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include "ftfc_reg.h"
#include "ulp/sys.h"
#include "ulp/flash.h"
#ifndef TEST_HISTORICAL_DRIVER
#include "flash_ftfc_cvm0146.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Mcu cvm_mcu;
static FtfcRegType regs;
static unsigned launched;
static uint32_t flags[32];
static unsigned stuck;
static unsigned polls;
static unsigned trace[32];
static unsigned snapshots;
static unsigned ahb_fault_at;
static unsigned inject_after_snapshot;
static uint32_t inject_flags;
static uint32_t inject_at_launch;
#ifdef TEST_HISTORICAL_DRIVER
static unsigned notified;
extern void FlashDrv_IrqHandler(FlashDrvType *);
static void on_done(void) { ++notified; }
#endif
static uint32_t command_hash = 2166136261U;
static unsigned irq_on_last_poll;
static unsigned suspend_at;
uint32_t host_snapshot(const FtfcRegType *reg)
{
    const uint32_t sampled = reg->FSTAT;
    ++snapshots;
    if (snapshots == inject_after_snapshot) regs.FSTAT |= inject_flags;
    if (snapshots == ahb_fault_at) return reg->FSTAT | FTFC_FSTAT_AHB_DEDF_MASK;
    return sampled;
}

static uintptr_t addresses[32];
static uint8_t lengths[32];
static int simulate_medium;
static unsigned fail_at;

static int map_medium(void)
{
    void *base = (void *)(uintptr_t)CVM_DFLASH_BASE;
#ifdef _WIN32
    void *mapped = VirtualAlloc(base, FLASH_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *mapped = mmap(base, FLASH_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#endif
    if (mapped != base) {
        return 0;
    }
    memset(mapped, 0xff, FLASH_BYTES);
    return 1;
}

static uint32_t run_medium(FtfcRegType *reg, uintptr_t addr)
{
    uint8_t *medium = (uint8_t *)addr;
    unsigned op = reg->FCCOB[0];
    uint32_t size = FLASHDRV_PHRASE_SIZE;
    if (op == FLASHDRV_OPCMD_SCTRD1S) size *= 1U + reg->FCCOB[5];
    if (op == FLASHDRV_OPCMD_SCTERS) size = FLASH_PAGE_SZ;
    if (addr < CVM_DFLASH_BASE || addr >= CVM_DFLASH_BASE + FLASH_BYTES ||
            size > CVM_DFLASH_BASE + FLASH_BYTES - addr) abort();
    if (op == FLASHDRV_OPCMD_SCTRD1S) {
        for (unsigned i = 0; i < size; ++i) if (medium[i] != 0xff) return FTFC_FSTAT_MGSTAT0_MASK;
    } else if (op == FLASHDRV_OPCMD_PRSPGM) {
        if (reg->FCCOB[5] != 1) abort();
        for (unsigned i = 0; i < size; ++i) {
            if (medium[i] != 0xff) abort();
            medium[i] = reg->FCCOB[6 + i];
        }
    } else if (op == FLASHDRV_OPCMD_PRSCHK) {
        for (unsigned i = 0; i < size; ++i) if (medium[i] != reg->FCCOB[5 + i]) return FTFC_FSTAT_MGSTAT0_MASK;
    } else if (op == FLASHDRV_OPCMD_SCTERS) {
        if (addr % FLASH_PAGE_SZ != 0) abort();
        memset(medium, 0xff, size);
    } else abort();
    return 0;
}

uint8_t host_ready(const FtfcRegType *reg)
{
    const uint8_t sampled = (reg->FSTAT & FTFC_FSTAT_CCIF_MASK) != 0;
    ++polls;
    if (irq_on_last_poll == polls) {
        regs.FSTAT |= FTFC_FSTAT_CCIF_MASK;
#ifdef TEST_HISTORICAL_DRIVER
        FlashDrv_IrqHandler(&cvm_mcu.flashDrv);
#endif
    }
    return sampled;
}

void host_launch(FtfcRegType *reg, uint8_t value)
{
    if (value != 1 || launched >= 32) {
        abort();
    }
    uintptr_t addr = reg->FCCOB[1] | ((uint32_t)reg->FCCOB[2] << 8) |
        ((uint32_t)reg->FCCOB[3] << 16) | ((uint32_t)reg->FCCOB[4] << 24);
    addresses[launched] = addr;
    lengths[launched] = reg->FCCOB[5];
    trace[launched] = reg->FCCOB[0];
    ++launched;
    printf("FCCOB=");
    for (unsigned i = 0; i < sizeof(reg->FCCOB); ++i) {
        const uint8_t byte = reg->FCCOB[i];
        printf("%02x", byte);
        command_hash = (command_hash ^ byte) * 16777619U;
    }
    puts("");
    reg->FSTAT |= inject_at_launch;
    const uint32_t sticky = reg->FSTAT & (FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_RSPERR_MASK | FTFC_FSTAT_FL_ERRF_MASK |
        FTFC_FSTAT_RDCOLERR_MASK | FTFC_FSTAT_ACCERR_MASK | FTFC_FSTAT_PVIOL_MASK |
        FTFC_FSTAT_FTFC_DEDF_MASK | FTFC_FSTAT_FTFC_SECF_MASK |
        FTFC_FSTAT_AHB_DEDF_MASK | FTFC_FSTAT_AHB_SECF_MASK);
    reg->FSTAT = sticky | flags[launched - 1];
    if (simulate_medium && fail_at != launched) reg->FSTAT |= run_medium(reg, addr);
    if (suspend_at == launched) reg->FCNFG |= FTFC_FCNFG_ERS_SUS_MASK;
    if (stuck != launched) {
        reg->FSTAT |= FTFC_FSTAT_CCIF_MASK;
    }
}

#define VERIFY(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s (commands=%u polls=%u)\n", __LINE__, #x, launched, polls); return 1; } } while (0)

/* Compare traces and product bytes in independent historical/candidate processes. */
static uint32_t medium_hash(void)
{
    const uint8_t *bytes = (const void *)(uintptr_t)CVM_DFLASH_BASE;
    uint32_t hash = 2166136261U;
    for (size_t i = 0; i < FLASH_BYTES; ++i) {
        hash = (hash ^ bytes[i]) * 16777619U;
    }
    return hash;
}

int main(int argc, char **argv)
{
    const uintptr_t addr = CVM_DFLASH_BASE + 64U * FLASH_PAGE_SZ;
    const char *test;
    const flash_region_t product = { addr, 2 * FLASH_PAGE_SZ };
    flash_blank_t obs = FLASH_NONBLANK;
    uint8_t data[16] = { 0 };
    const uint8_t pattern[16] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16 };
    VERIFY(map_medium());
    if (argc != 2 && argc != 3) return 2;
    test = argv[1];
    regs.FSTAT = FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK;
    FlashDrv_Init(&cvm_mcu.flashDrv, &regs);
    if (strcmp(test, "access") == 0) {
        flags[0] = FTFC_FSTAT_ACCERR_MASK | FTFC_FSTAT_MGSTAT0_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_ACCESS);
        VERIFY(launched == 1 && obs == FLASH_NONBLANK);
    } else if (strcmp(test, "erase-gate") == 0) {
        flags[0] = FTFC_FSTAT_PVIOL_MASK;
        VERIFY(flash_erase_sector(&product, addr) == FLASH_PROTECTED);
        VERIFY(launched == 1 && obs == FLASH_NONBLANK);
    } else if (strcmp(test, "stuck") == 0) {
        stuck = 1;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_OUTCOME_UNKNOWN);
        VERIFY(launched == 1 && obs == FLASH_NONBLANK);
    } else if (strcmp(test, "blank") == 0) {
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_OK);
        VERIFY(obs == FLASH_BLANK && launched == 1);
    } else if (strcmp(test, "data") == 0) {
        flags[0] = FTFC_FSTAT_MGSTAT0_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_OK);
        VERIFY(obs == FLASH_NONBLANK && launched == 1);
    } else if (strcmp(test, "prebusy") == 0) {
        regs.FSTAT = 0;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_BUSY);
        VERIFY(launched == 0 && regs.FCCOB[0] == 0 && obs == FLASH_NONBLANK);
    } else if (strcmp(test, "endpoints") == 0) {
        VERIFY(flash_probe(&product, addr + 2040, 8, &obs) == FLASH_OK && obs == FLASH_BLANK);
        VERIFY(addresses[0] == addr + 2040 && lengths[0] == 0);
        VERIFY(flash_probe(&product, addr + 1016, 16, &obs) == FLASH_OK);
        VERIFY(addresses[1] == addr + 1016 && addresses[2] == addr + 1024);
        VERIFY(lengths[1] == 0 && lengths[2] == 0);
        VERIFY(flash_probe(&product, addr, 1024, &obs) == FLASH_OK && lengths[3] == 127);
        const uintptr_t end = CVM_DFLASH_BASE + FLASH_BYTES;
        const flash_region_t last = {end - FLASH_PAGE_SZ, FLASH_PAGE_SZ};
        VERIFY(flash_probe(&last, end - 8, 8, &obs) == FLASH_OK && obs == FLASH_BLANK);
        VERIFY(launched == 5);
    } else if (strcmp(test, "reject") == 0) {
        VERIFY(flash_probe(&product, addr - 8, 8, &obs) == FLASH_INVALID);
        VERIFY(flash_probe(&product, addr + 2040, 16, &obs) == FLASH_INVALID);
        VERIFY(flash_probe(&product, addr, SIZE_MAX, &obs) == FLASH_INVALID);
        VERIFY(flash_probe(&product, addr, 0, &obs) == FLASH_INVALID);
        VERIFY(flash_probe(&product, addr + 1, 8, &obs) == FLASH_INVALID);
        VERIFY(flash_probe(&product, addr, 7, &obs) == FLASH_INVALID);
        VERIFY(flash_probe(&product, addr, 8, NULL) == FLASH_INVALID);
        VERIFY(flash_probe(NULL, addr, 8, &obs) == FLASH_INVALID);
        flash_region_t bad = { addr + 8, 1024 };
        VERIFY(flash_probe(&bad, addr + 8, 8, &obs) == FLASH_INVALID);
        bad.start = UINTPTR_MAX - 1023; bad.bytes = 2048;
        VERIFY(flash_probe(&bad, bad.start, 8, &obs) == FLASH_INVALID);
        VERIFY(flash_read_checked(&product, addr + 2047, data, 2) == FLASH_INVALID);
        VERIFY(flash_read_checked(&product, addr, NULL, 1) == FLASH_INVALID);
        VERIFY(flash_program(&product, addr, NULL, 8) == FLASH_INVALID);
        VERIFY(flash_erase_sector(&product, addr + 8) == FLASH_INVALID);
        VERIFY(flash_erase_sector(&product, addr + product.bytes) == FLASH_INVALID);
        VERIFY(flash_erase_sector(&product, addr - FLASH_PAGE_SZ) == FLASH_INVALID);
#ifdef TEST_HISTORICAL_DRIVER
        VERIFY(FlashDrv_DFlashSectionChecked(&cvm_mcu.flashDrv, FLASHDRV_DF_PROBE,
            (uint32_t)addr + 1016, 16) == FLASHDRV_DF_INVALID);
        VERIFY(FlashDrv_DFlashSectionChecked(&cvm_mcu.flashDrv, FLASHDRV_DF_ERASE_SECTOR,
            (uint32_t)addr + 8, 1024) == FLASHDRV_DF_INVALID);
#else
        VERIFY(ftfc_section_checked(&cvm_mcu.flashDrv, FTFC_DF_PROBE,
            (uint32_t)addr + 1016, 16) == FTFC_DF_INVALID);
        VERIFY(ftfc_section_checked(&cvm_mcu.flashDrv, FTFC_DF_ERASE_SECTOR,
            (uint32_t)addr + 8, 1024) == FTFC_DF_INVALID);
#endif
        VERIFY(launched == 0 && obs == FLASH_NONBLANK);
    } else if (strcmp(test, "multi-error") == 0) {
        flags[0] = FTFC_FSTAT_MGSTAT0_MASK;
        flags[1] = FTFC_FSTAT_FTFC_SECF_MASK | FTFC_FSTAT_MGSTAT0_MASK;
        obs = FLASH_BLANK;
        VERIFY(flash_probe(&product, addr + 1016, 16, &obs) == FLASH_ECC_CORRECTED);
        VERIFY(launched == 2 && obs == FLASH_BLANK);
    } else if (strcmp(test, "priority") == 0) {
        static const uint32_t added[] = { FTFC_FSTAT_RSPERR_MASK, FTFC_FSTAT_RDCOLERR_MASK,
            FTFC_FSTAT_PVIOL_MASK, FTFC_FSTAT_ACCERR_MASK, FTFC_FSTAT_FTFC_DEDF_MASK,
            FTFC_FSTAT_FTFC_SECF_MASK, FTFC_FSTAT_AHB_DEDF_MASK, FTFC_FSTAT_AHB_SECF_MASK };
        static const flash_result_t expected[] = { FLASH_IO, FLASH_IO, FLASH_PROTECTED,
            FLASH_ACCESS, FLASH_ECC_UNCORRECTABLE, FLASH_ECC_CORRECTED, FLASH_ECC_UNCORRECTABLE, FLASH_ECC_CORRECTED };
        for (unsigned i = 0; i < sizeof(added) / sizeof(added[0]); ++i) {
            regs.FSTAT = FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK; /* independent initial state for this vector */
            flags[i] = FTFC_FSTAT_MGSTAT0_MASK | added[i];
            VERIFY(flash_probe(&product, addr, 8, &obs) == expected[i]);
            VERIFY(obs == FLASH_NONBLANK && launched == i + 1);
        }
    } else if (strcmp(test, "quarantine") == 0) {
        flash_timeout_info_t info = { 0 };
        VERIFY(!flash_observe_timeout(&info));
        stuck = 1;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_OUTCOME_UNKNOWN);
        VERIFY(launched == 1 && polls == FLASHDRV_CHECKED_POLL_LIMIT);
        VERIFY(flash_observe_timeout(&info) && !info.completed_late);
        VERIFY(info.address == addr && info.opcode == FLASHDRV_OPCMD_SCTRD1S);
        VERIFY(flash_erase_sector(&product, addr) == FLASH_QUARANTINED);
        regs.FSTAT = FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK | FTFC_FSTAT_ACCERR_MASK; /* late completion */
        VERIFY(flash_observe_timeout(&info) && info.completed_late);
        VERIFY(info.controller_status == regs.FSTAT && launched == 1);
        FlashDrv_Init(&cvm_mcu.flashDrv, &regs); /* reinitializing a C object is not a controller reset */
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_QUARANTINED);
        VERIFY(flash_read_checked(&product, addr, data, 8) == FLASH_QUARANTINED);
        VERIFY(flash_program(&product, addr, data, 8) == FLASH_QUARANTINED);
        VERIFY(flash_erase_sector(&product, addr) == FLASH_QUARANTINED);
#ifdef TEST_HISTORICAL_DRIVER
        VERIFY(FlashDrv_Read1sSection(&cvm_mcu.flashDrv, (void *)addr, 8) == FLASHDRV_STATUS_BUSY);
        VERIFY(FlashDrv_ProgramPhrase(&cvm_mcu.flashDrv, (void *)addr, data, true) == FLASHDRV_STATUS_BUSY);
        VERIFY(FlashDrv_CheckEccState(&cvm_mcu.flashDrv, (void *)addr) == FLASHDRV_STATUS_BUSY);
        VERIFY(FlashDrv_EraseSector(&cvm_mcu.flashDrv, (void *)addr, FLASHDRV_SCTERS_RETRY) == FLASHDRV_STATUS_BUSY);
        VERIFY(regs.FSTAT == (FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK | FTFC_FSTAT_ACCERR_MASK));
        cvm_mcu.flashDrv.callback = on_done;
        FlashDrv_IrqHandler(&cvm_mcu.flashDrv);
        VERIFY(notified == 0);
#endif
        VERIFY(regs.FSTAT == (FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK | FTFC_FSTAT_ACCERR_MASK));
        VERIFY(launched == 1 && obs == FLASH_NONBLANK);
    } else if (strcmp(test, "program-read") == 0) {
        simulate_medium = 1;
        VERIFY(flash_program(&product, addr, pattern, 16) == FLASH_OK);
        VERIFY(launched == 5 && trace[0] == FLASHDRV_OPCMD_SCTRD1S);
        VERIFY(trace[1] == FLASHDRV_OPCMD_PRSPGM && trace[2] == FLASHDRV_OPCMD_PRSCHK);
        VERIFY(trace[3] == FLASHDRV_OPCMD_PRSPGM && trace[4] == FLASHDRV_OPCMD_PRSCHK);
        VERIFY(flash_read_checked(&product, addr + 3, data, 10) == FLASH_OK && memcmp(data, pattern + 3, 10) == 0);
        VERIFY(launched == 11);
        VERIFY(flash_program(&product, addr, pattern, 8) == FLASH_NOT_ERASED && launched == 12);
        VERIFY(flash_erase_sector(&product, addr) == FLASH_OK && launched == 15);
        VERIFY(trace[13] == FLASHDRV_OPCMD_SCTERS && lengths[13] == FLASHDRV_SCTERS_RETRY);
        VERIFY(flash_erase_sector(&product, addr) == FLASH_OK && launched == 16);
        VERIFY(flash_read_checked(&product, addr + 1, data, 4) == FLASH_OK && launched == 17);
        VERIFY(data[0] == 0xff && data[3] == 0xff);
    } else if (strcmp(test, "prefix") == 0) {
        simulate_medium = 1;
        fail_at = 4;
        flags[3] = FTFC_FSTAT_PVIOL_MASK;
        VERIFY(flash_program(&product, addr, pattern, 16) == FLASH_PROTECTED);
        VERIFY(launched == 4 && memcmp((const void *)addr, pattern, 8) == 0);
        VERIFY(((const uint8_t *)addr)[8] == 0xff);
    } else if (strcmp(test, "post-erase") == 0) {
        flags[0] = FTFC_FSTAT_MGSTAT0_MASK;
        flags[2] = FTFC_FSTAT_MGSTAT0_MASK;
        VERIFY(flash_erase_sector(&product, addr) == FLASH_VERIFY && launched == 3);
    } else if (strcmp(test, "read-ecc") == 0) {
        flags[0] = FTFC_FSTAT_MGSTAT0_MASK;
        flags[1] = FTFC_FSTAT_MGSTAT0_MASK | FTFC_FSTAT_ACCERR_MASK;
        VERIFY(flash_read_checked(&product, addr, data, 3) == FLASH_ACCESS && launched == 2);
        flags[2] = FTFC_FSTAT_MGSTAT0_MASK;
        flags[3] = FTFC_FSTAT_MGSTAT0_MASK | FTFC_FSTAT_FTFC_DEDF_MASK;
        VERIFY(flash_read_checked(&product, addr, data, 3) == FLASH_ECC_UNCORRECTABLE && launched == 4);
        regs.FSTAT = FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK; /* next independent read case */
        flags[4] = FTFC_FSTAT_MGSTAT0_MASK;
        flags[5] = FTFC_FSTAT_MGSTAT0_MASK;
        flags[6] = FTFC_FSTAT_MGSTAT0_MASK;
        VERIFY(flash_read_checked(&product, addr, data, 3) == FLASH_VERIFY && launched == 7);
    } else if (strcmp(test, "program-timeout") == 0) {
        simulate_medium = 1;
        stuck = 2;
        VERIFY(flash_program(&product, addr, pattern, 8) == FLASH_OUTCOME_UNKNOWN);
        regs.FSTAT = FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK;
        VERIFY(flash_program(&product, addr, pattern, 8) == FLASH_QUARANTINED);
        VERIFY(launched == 2 && memcmp((const void *)addr, pattern, 8) == 0);
    } else if (strcmp(test, "erase-timeout") == 0) {
        flags[0] = FTFC_FSTAT_MGSTAT0_MASK;
        stuck = 2;
        VERIFY(flash_erase_sector(&product, addr) == FLASH_OUTCOME_UNKNOWN && launched == 2);
        regs.FSTAT = FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK;
        VERIFY(flash_erase_sector(&product, addr) == FLASH_QUARANTINED && launched == 2);
#ifdef TEST_HISTORICAL_DRIVER
    } else if (strcmp(test, "legacy-sdk") == 0) {
        flags[0] = FTFC_FSTAT_MGSTAT0_MASK;
        VERIFY(FlashDrv_Read1sSection(&cvm_mcu.flashDrv, (void *)addr, 8) == FLASHDRV_STATUS_ERROR);
        VERIFY(FlashDrv_Read1sSection(&cvm_mcu.flashDrv, (void *)addr, 8) == FLASHDRV_STATUS_SUCCESS);
        VERIFY(launched == 2);
#endif
    } else if (strcmp(test, "eee") == 0) {
        cvm_mcu.flashDrv.eeevld = true;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_ACCESS && launched == 0);
    } else if (strcmp(test, "bus-sticky") == 0) {
        flags[0] = FTFC_FSTAT_RSPERR_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_IO);
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_IO && launched == 1);
        VERIFY((regs.FSTAT & FTFC_FSTAT_RSPERR_MASK) != 0U);
    } else if (strcmp(test, "autoload") == 0) {
        regs.FSTAT |= FTFC_FSTAT_FL_ERRF_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_IO && launched == 0);
    } else if (strcmp(test, "board-fstat") == 0) {
        static const uint32_t board_status[] = { 0x00101280U, 0x03101280U };
        for (unsigned i = 0; i < 2; ++i) {
            regs.FSTAT = board_status[i];
            FlashDrv_Init(&cvm_mcu.flashDrv, &regs);
            const flash_result_t expected[] = { FLASH_ACCESS, FLASH_PRIOR_ECC_UNCORRECTABLE };
            VERIFY(flash_probe(&product, addr, 8, &obs) == expected[i]);
            VERIFY(flash_erase_sector(&product, addr) == expected[i] && launched == 0);
            VERIFY(regs.FSTAT == board_status[i]);
        }
    } else if (strcmp(test, "ahb-read") == 0) {
        flags[0] = FTFC_FSTAT_MGSTAT0_MASK;
        /* Probe and ECC preflight each snapshot twice before launch, once at completion. */
        ahb_fault_at = 7;
        VERIFY(flash_read_checked(&product, addr, data, 8) == FLASH_ECC_UNCORRECTABLE);
        VERIFY(launched == 2 && snapshots == 7);
    } else if (strcmp(test, "prior-sec") == 0) {
        regs.FSTAT |= FTFC_FSTAT_AHB_SECF_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_PRIOR_ECC_CORRECTED);
        VERIFY(regs.FSTAT == (FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK | FTFC_FSTAT_AHB_SECF_MASK));
        VERIFY(launched == 0);
    } else if (strcmp(test, "ecc-during-prepare") == 0) {
        inject_after_snapshot = 1;
        inject_flags = FTFC_FSTAT_AHB_DEDF_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_PRIOR_ECC_UNCORRECTABLE);
        VERIFY(launched == 0 && (regs.FSTAT & inject_flags) != 0U && obs == FLASH_NONBLANK);
    } else if (strcmp(test, "bus-during-prepare") == 0) {
        inject_after_snapshot = 1;
        inject_flags = FTFC_FSTAT_RSPERR_MASK;
        VERIFY(flash_erase_sector(&product, addr) == FLASH_IO);
        VERIFY(launched == 0 && (regs.FSTAT & inject_flags) != 0U);
    } else if (strcmp(test, "ecc-at-launch") == 0) {
        inject_at_launch = FTFC_FSTAT_AHB_SECF_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_ECC_CORRECTED);
        VERIFY(launched == 1 && (regs.FSTAT & inject_at_launch) != 0U && obs == FLASH_NONBLANK);
    } else if (strcmp(test, "command-w1c") == 0) {
        regs.FSTAT |= FTFC_FSTAT_ACCERR_MASK | FTFC_FSTAT_PVIOL_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_OK && launched == 1);
        VERIFY((regs.FSTAT & (FTFC_FSTAT_ACCERR_MASK | FTFC_FSTAT_PVIOL_MASK)) == 0U);
    } else if (strcmp(test, "ownership") == 0) {
        regs.FCNFG = FTFC_FCNFG_CCIF_IE_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_BUSY && launched == 0);
#ifdef TEST_HISTORICAL_DRIVER
        cvm_mcu.flashDrv.callback = on_done;
        FlashDrv_IrqHandler(&cvm_mcu.flashDrv);
        VERIFY(notified == 1);
#endif
        regs.FCNFG = FTFC_FCNFG_ERS_SUS_MASK;
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_BUSY && launched == 0);
        regs.FCNFG = 0;
        regs.FSTAT = FTFC_FSTAT_CCIF_MASK; /* autoload not complete */
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_BUSY && launched == 0);
    } else if (strcmp(test, "irq-window") == 0) {
        stuck = 1;
        irq_on_last_poll = FLASHDRV_CHECKED_POLL_LIMIT;
#ifdef TEST_HISTORICAL_DRIVER
        cvm_mcu.flashDrv.callback = on_done;
#endif
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_OUTCOME_UNKNOWN);
#ifdef TEST_HISTORICAL_DRIVER
        VERIFY(notified == 0);
#endif
        VERIFY(launched == 1);
    } else if (strcmp(test, "suspend-during-erase") == 0) {
        flags[0] = FTFC_FSTAT_MGSTAT0_MASK;
        suspend_at = 2;
        flash_timeout_info_t info;
        VERIFY(flash_erase_sector(&product, addr) == FLASH_OUTCOME_UNKNOWN);
        VERIFY(launched == 2 && flash_observe_timeout(&info) && info.suspended && !info.completed_late);
        VERIFY(flash_erase_sector(&product, addr) == FLASH_QUARANTINED && launched == 2);
    } else if (strcmp(test, "program-verify-timeout") == 0 ||
               strcmp(test, "read-preflight-timeout") == 0 ||
               strcmp(test, "read-verify-timeout") == 0) {
        flash_timeout_info_t info;
        simulate_medium = 1;
        if (strcmp(test, "program-verify-timeout") == 0) {
            stuck = 3;
            VERIFY(flash_program(&product, addr, pattern, 8) == FLASH_OUTCOME_UNKNOWN);
            VERIFY(memcmp((const void *)addr, pattern, 8) == 0);
        } else {
            memcpy((void *)addr, pattern, 8);
            stuck = 3;
            if (strcmp(test, "read-preflight-timeout") == 0) stuck = 2;
            VERIFY(flash_read_checked(&product, addr, data, 8) == FLASH_OUTCOME_UNKNOWN);
        }
        VERIFY(launched == stuck && flash_observe_timeout(&info));
        VERIFY(info.address == addr && info.opcode == FLASHDRV_OPCMD_PRSCHK && !info.completed_late);
        regs.FSTAT = FTFC_FSTAT_CCIF_MASK; /* Terminal flag without autoload done. */
        VERIFY(flash_observe_timeout(&info) && !info.completed_late);
        regs.FSTAT |= FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_FL_ERRF_MASK;
        VERIFY(flash_observe_timeout(&info) && !info.completed_late);
        regs.FSTAT &= ~FTFC_FSTAT_FL_ERRF_MASK; /* Model late status transition. */
        regs.FCNFG |= FTFC_FCNFG_ERS_SUS_MASK;
        VERIFY(flash_observe_timeout(&info) && info.suspended && !info.completed_late);
        regs.FCNFG = 0;
        VERIFY(flash_observe_timeout(&info) && info.completed_late);
        FlashDrv_Init(&cvm_mcu.flashDrv, &regs);
        VERIFY(flash_probe(&product, addr, 8, &obs) == FLASH_QUARANTINED);
        VERIFY(flash_read_checked(&product, addr, data, 8) == FLASH_QUARANTINED);
        VERIFY(flash_program(&product, addr, pattern, 8) == FLASH_QUARANTINED);
        VERIFY(flash_erase_sector(&product, addr) == FLASH_QUARANTINED);
        VERIFY(launched == stuck && info.address == addr && info.opcode == FLASHDRV_OPCMD_PRSCHK);
    } else return 2;
    printf("PASS %s commands=%u polls=%u trace=%08lx medium=%08lx status=%08lx obs=%u data=",
           test, launched, polls, (unsigned long)command_hash, (unsigned long)medium_hash(),
           (unsigned long)regs.FSTAT, (unsigned)obs);
    for (unsigned i = 0; i < sizeof(data); ++i) printf("%02x", data[i]);
    puts("");
    if (argc == 3) {
        FILE *image = fopen(argv[2], "wb");
        VERIFY(image != NULL);
        const size_t bytes = fwrite((const void *)(uintptr_t)CVM_DFLASH_BASE, 1, FLASH_BYTES, image);
        VERIFY(fclose(image) == 0 && bytes == FLASH_BYTES);
    }
    return 0;
}
