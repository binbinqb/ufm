/**
 * @file    systick_startup.c
 * @brief   Check what the CVM0146 startup path allows after a SysTick decision.
 * @details Runs the real sys_init and interrupt handler; clock and core registers are simulated.
 * @par File type
 * Host test.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-22
 */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "ulp/sys.h"
#include TIME_IMPLEMENTATION

struct tick_regs host_tick;
struct scb_regs host_scb;
static jmp_buf stopped;
static const char *scenario;
static unsigned clock_queries, configurations, priority, ready, product_steps, callbacks;
static unsigned primask, basepri, faultmask;

static bool is_case(const char *name) { return strcmp(scenario, name) == 0; }

bool ClockDrv_GetFreq(int *drv, int source, uint32_t *hz)
{
    assert(drv == &cvm_mcu.clockDrv && source == CLOCKDRV_CORE);
    ++clock_queries;
    if (is_case("query-error")) {
        *hz = 120000000U; /* An out value on error must not be used. */
        return false;
    }
    *hz = CONFIG_CORE_MHZ * 1000000U;
    if (is_case("zero")) *hz = 0;
    if (is_case("low")) *hz = 999;
    if (is_case("wrong-profile")) *hz = 48000000U;
    if (is_case("fractional")) *hz += 1U;
    if (is_case("high")) *hz = UINT32_MAX;
    return true;
}

uint32_t __get_PRIMASK(void) { return primask; }
uint32_t __get_BASEPRI(void) { return basepri; }
uint32_t __get_FAULTMASK(void) { return faultmask; }
void __disable_irq(void) { primask = 1; }
void host_stop(void) { longjmp(stopped, 1); }
void NVIC_SetPriority(int irq, uint32_t value) { assert(irq == SysTick_IRQn); priority = value; }
#include "cmsis_systick.inc"

/* Use the actual CMSIS implementation in normal cases. Forced return and
 * ignored writes model interface faults; they are not chip measurements. */
uint32_t SysTick_Config(uint32_t counts)
{
    ++configurations;
    if (is_case("cmsis-error")) return 1;
    uint32_t status = cmsis_config(counts);
    if (is_case("bad-load")) --host_tick.LOAD;
    if (is_case("no-irq")) host_tick.CTRL &= ~SysTick_CTRL_TICKINT_Msk;
    if (is_case("no-core")) host_tick.CTRL &= ~SysTick_CTRL_CLKSOURCE_Msk;
    if (is_case("disabled")) host_tick.CTRL &= ~SysTick_CTRL_ENABLE_Msk;
    return status;
}

void Mcu_Init(McuType *mcu)
{
    static FtfcRegType flash_bank = {.FSTAT = FTFC_FSTAT_FL_DONE_MASK};
    assert(mcu == &cvm_mcu);
    mcu->flashDrv.reg = &flash_bank;
}
void sys_timer_init(void) {}
void __sys_init(void) {}
int gpio_init(void)
{
    ++product_steps;
    if (is_case("gpio-error")) {
        return -1;
    }
    return 0;
}
void led_init(void) { ++product_steps; }
void console_Init(void) { ++product_steps; }
void shell_Init(void) { ++product_steps; }
bool wdg_init(void) { ++product_steps; return true; }
void wdg_service(void) {}
void __sys_ready(void) { ++ready; }
void __sys_tick(void) { ++callbacks; }

int main(int argc, char **argv)
{
    assert(argc == 2);
    scenario = argv[1];
    if (is_case("cmsis-range")) {
        assert(cmsis_config(0U) == 1U);
        assert(cmsis_config(0x01000000U) == 0U);
        assert(host_tick.LOAD == 0x00FFFFFFU);
        assert(cmsis_config(0x01000001U) == 1U);
        assert(host_tick.LOAD == 0x00FFFFFFU);
        return 0;
    }
    if (is_case("primask")) primask = 1;
    if (is_case("basepri")) basepri = 0x40U;
    if (is_case("faultmask")) faultmask = 1;
    host_tick.CTRL = 7U; /* stale Boot SysTick should be disabled on failure */
    if (setjmp(stopped) == 0) {
        sys_init();
#ifdef OLD_TIMEBASE
        printf("old sys_init returned: LOAD=%u CTRL=%u product_steps=%u ready=%u\n",
               (unsigned)host_tick.LOAD, (unsigned)host_tick.CTRL, product_steps, ready);
#else
        assert(is_case("normal"));
        assert(configurations == 1 && host_tick.LOAD == CONFIG_CORE_MHZ * 1000U - 1U);
        assert(host_tick.CTRL == 7U && priority == 15 && product_steps == 5 && ready == 1);
        assert(time_now_ms() == 0 && time_get(0) == 1);
        /* A stopped tick must not block a zero or negative delay. */
        mdelay(0);
        mdelay(-1);
        assert(time_now_ms() == 0);
        SysTick_Handler();
        assert(time_now_ms() == 1 && callbacks == 1);

        /* FFFFFFFF -> 0 -> 1. Legacy deadline zero is reserved. */
        time_on_sync(-2);
        assert(time_now_ms() == UINT32_MAX);
        time_t deadline = time_get(1);
        assert(deadline == 1 && time_left(deadline) == 2);
        SysTick_Handler();
        mdelay(0);
        assert(time_now_ms() == 0 && time_left(deadline) == 1);
        SysTick_Handler();
        assert(time_left(deadline) == 0);
        SysTick_Handler();
        assert(time_left(deadline) == -1);
#endif
    } else {
#ifndef OLD_TIMEBASE
        if (is_case("gpio-error")) {
            assert(product_steps == 1 && ready == 0 && clock_queries == 1);
            return 0;
        }
        assert(!is_case("normal") && ready == 0 && product_steps == 0);
        assert(primask != 0 && host_tick.CTRL == 0 && host_scb.ICSR == SCB_ICSR_PENDSTCLR_Msk);
        if (is_case("query-error")) {
            assert(configurations == 0 && systick_start_failure == SYSTICK_CLOCK_QUERY);
        } else if (is_case("primask") || is_case("basepri") || is_case("faultmask")) {
            assert(configurations == 0 && systick_start_failure == SYSTICK_IRQ_MASKED);
        } else if (is_case("cmsis-error")) {
            assert(configurations == 1 && systick_start_failure == SYSTICK_CONFIG_REJECTED);
        } else if (is_case("bad-load") || is_case("no-irq") || is_case("no-core") || is_case("disabled")) {
            assert(configurations == 1 && systick_start_failure == SYSTICK_REGISTER_MISMATCH);
        } else {
            assert(configurations == 0 && systick_start_failure == SYSTICK_CORE_FREQUENCY);
        }
#endif
    }
    assert(clock_queries == 1);
    return 0;
}
