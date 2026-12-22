/**
 * @file    startup_clock.c
 * @brief   Exercise the real pre-runtime SystemInit entry against clock hardware states.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-22
 */
#include <assert.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "startup_clock_host.h"
#include CLOCK_IMPLEMENTATION

union host_acg_bank acg;
ScgRegType scg;
FtfcRegType ftfc;
SimRegType sim;
struct host_cache cache;
struct host_scb scb;
struct host_aips aips;
static struct host_systick tick;
static jmp_buf fail_stop;
static const char *scenario;
static unsigned firc_reads, sosc_reads, delay_reads, lock_reads, select_reads;
static unsigned access_limit;

static int is_case(const char *name) { return strcmp(scenario, name) == 0; }

AcgRegType *host_acg(void)
{
    unsigned requested = AcgReg_GetSysSrcSys(&acg.regs);
    unsigned selected = (acg.hw.st & ACG_ST_SYS_ST_MASK) >> ACG_ST_SYS_ST_SHIFT;

    if (requested == 0 && selected != 0) {
        ++firc_reads;
        if (!is_case("firc") && firc_reads >= access_limit) {
            acg.hw.st &= ~ACG_ST_SYS_ST_MASK;
        }
    }
    if (AcgReg_GetEnSosc(&acg.regs)) {
        ++sosc_reads;
        if (!is_case("crystal") && sosc_reads >= access_limit) {
            acg.hw.st |= ACG_ST_SOSC_RDY_MASK;
        }
    }
    if (is_case("pending-source") && AcgReg_GetPllM(&acg.regs) != 0) {
        assert(requested != 1); /* Reclaim the Boot request before programming PLL. */
    }
    if (AcgReg_GetEnPll(&acg.regs)) {
        ++lock_reads;
        if (!is_case("lock") && lock_reads >= access_limit) {
            acg.hw.st |= ACG_ST_PLL_LOCK_MASK;
        }
    } else {
        acg.hw.st &= ~ACG_ST_PLL_LOCK_MASK;
    }
    if (requested == 2 && (acg.hw.st & ACG_ST_PLL_LOCK_MASK)) {
        if (is_case("lost-lock")) {
            acg.hw.st &= ~ACG_ST_PLL_LOCK_MASK;
        }
        ++select_reads;
        if (!is_case("select") && select_reads >= access_limit) {
            acg.hw.st = (acg.hw.st & ~ACG_ST_SYS_ST_MASK) | (2U << ACG_ST_SYS_ST_SHIFT);
        }
    }
    return &acg.regs;
}

struct host_systick *host_systick(void)
{
    if (tick.CTRL & SysTick_CTRL_ENABLE_Msk) {
        ++delay_reads;
        if (!is_case("delay") && delay_reads >= access_limit) {
            tick.CTRL |= SysTick_CTRL_COUNTFLAG_Msk;
        }
    }
    return &tick;
}

void host_stopped(void) { longjmp(fail_stop, 1); }

int main(int argc, char **argv)
{
    assert(argc == 2);
    assert(offsetof(AcgRegType, ST) == offsetof(union host_acg_bank, hw.st));
    scenario = argv[1];
    access_limit = 3;
#ifndef VENDOR_BASELINE
    if (is_case("last-read")) {
        access_limit = CLOCK_POLL_READS;
    }
    if (is_case("too-late")) {
        access_limit = CLOCK_POLL_READS + 1U;
    }
#endif
    acg.hw.st = ACG_ST_FIRC_RDY_MASK;
    if (is_case("pending-source")) {
        AcgReg_SetSysSrcSys(&acg.regs, 1);
    }
    if (is_case("firc") || is_case("handoff")) {
        AcgReg_SetSysSrcSys(&acg.regs, 1);
        acg.hw.st |= 1U << ACG_ST_SYS_ST_SHIFT;
    }
    if (is_case("no-firc")) {
        AcgReg_SetSysSrcSys(&acg.regs, 1);
        acg.hw.st = 1U << ACG_ST_SYS_ST_SHIFT;
    }
    aips.PACRH = 0xA5U;
    if (setjmp(fail_stop) == 0) {
        SystemInit();
#ifdef VENDOR_BASELINE
        printf("old SystemInit returned; SYS_ST=%u\n", (unsigned)AcgReg_GetStSysSt(&acg.regs));
#else
        assert(is_case("cold") || is_case("handoff") || is_case("pending-source") || is_case("last-read"));
        assert(AcgReg_GetStSysSt(&acg.regs) == 2);
        assert(ScgReg_GetCsrDivApb(&scg) == 1);
        assert(ScgReg_GetCsrDivCntFls(&scg) == 14);
        assert(FtfcReg_GetFcnfgBusReadTm(&ftfc) == 2);
        assert(AcgReg_GetPllPosDiv(&acg.regs) == 3);
#ifdef _USE_EXT_OSC_
        assert(AcgReg_GetPllClkIn(&acg.regs) == 2 && AcgReg_GetPllM(&acg.regs) == 45);
        assert(delay_reads >= access_limit && tick.CTRL == SysTick_CTRL_CLKSOURCE_Msk);
#else
        assert(AcgReg_GetPllClkIn(&acg.regs) == 0 && AcgReg_GetPllM(&acg.regs) == 15);
        assert(delay_reads == 0);
#endif
        assert(scb.CPACR == (0xFUL << 20U) && aips.PACRH == 0);
#endif
    } else {
#ifndef VENDOR_BASELINE
        assert(scb.CPACR == 0 && aips.PACRH == 0xA5U);
        if (is_case("no-firc")) {
            assert(startup_clock_failure == CLOCK_FIRC_READY && AcgReg_GetSysSrcSys(&acg.regs) == 1);
        } else if (is_case("firc")) {
            assert(startup_clock_failure == CLOCK_FIRC_SWITCH);
            assert(AcgReg_GetPllM(&acg.regs) == 0);
        } else if (is_case("crystal")) {
            assert(startup_clock_failure == CLOCK_SOSC_READY);
            assert(AcgReg_GetEnPll(&acg.regs) == 0);
        } else if (is_case("delay")) {
            assert(startup_clock_failure == CLOCK_SOSC_SETTLE);
            assert(AcgReg_GetEnPll(&acg.regs) == 0 && tick.CTRL == SysTick_CTRL_CLKSOURCE_Msk);
            assert(tick.LOAD == 0 && tick.VAL == 0);
        } else if (is_case("lock") || is_case("too-late")) {
            assert(startup_clock_failure == CLOCK_PLL_LOCK && AcgReg_GetSysSrcSys(&acg.regs) == 0);
        } else {
            assert(startup_clock_failure == CLOCK_PLL_SWITCH);
            if (is_case("lost-lock")) {
                assert(AcgReg_GetStSysSt(&acg.regs) == 2);
                assert(AcgReg_GetStPllLock(&acg.regs) == 0);
            } else {
                assert(is_case("select"));
                assert(AcgReg_GetStSysSt(&acg.regs) != 2);
            }
        }
        assert(acg.regs.LOCK == 0 && scg.LOCK == 0);
#endif
    }
    return 0;
}
