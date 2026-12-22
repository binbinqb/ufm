/**
 * @file    startup_clock_host.h
 * @brief   Model clock status transitions without accessing CVM0146 hardware.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-22
 */
#ifndef STARTUP_CLOCK_HOST_H
#define STARTUP_CLOCK_HOST_H

#include <stdint.h>
#include "scg_reg.h"
#include "ftfc_reg.h"
#include "sim_reg.h"
#include "acg_reg.h"

/* Keep SDK register setters and layout, simulate the read-only status via a
 * separate union view. Real ACG_ST is changed by clock hardware, not C. */
union host_acg_bank {
    AcgRegType regs;
    struct {
        uint32_t osc, pll, en, st;
    } hw;
};
struct host_systick { volatile uint32_t CTRL, LOAD, VAL; };
struct host_cache { volatile uint32_t CTRL; };
struct host_scb { volatile uint32_t CPACR; };
struct host_aips { volatile uint32_t PACRA, PACRB, PACRC, PACRD, PACRE, PACRF, PACRG, PACRH; };

extern union host_acg_bank acg;
extern ScgRegType scg;
extern FtfcRegType ftfc;
extern SimRegType sim;
extern struct host_cache cache;
extern struct host_scb scb;
extern struct host_aips aips;
AcgRegType *host_acg(void);
struct host_systick *host_systick(void);
void host_stopped(void);

#define ACG (host_acg())
#define SCG (&scg)
#define FTFC (&ftfc)
#define SIM (&sim)
#define CACHE (&cache)
#define SCB (&scb)
#define AIPS (&aips)
#define SysTick (host_systick())
#define SysTick_CTRL_COUNTFLAG_Msk (1UL << 16U)
#define SysTick_CTRL_CLKSOURCE_Msk (1UL << 2U)
#define SysTick_CTRL_ENABLE_Msk (1UL)
#define __NOP() host_stopped()
#endif
