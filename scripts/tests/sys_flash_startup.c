/**
 * @file    sys_flash_startup.c
 * @brief   Check startup admission using the actual CVM0146 platform source.
 * @details Real FTFC layout and masks; platform side effects are modeled.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-26
 */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ulp/sys.h"
#include SYS_IMPLEMENTATION

static FtfcRegType bank = {
    .FCNFG = 0xA5U, .FSEC = 0xF2U, .PFPROT0 = 0x55AAU,
    .PFPROT1 = 0xAA55U, .DFPROT = 0x42U, .EFPROT = 0xA5U,
    .FCCOB = {0x55U, 0xAAU, 0x12U, 0x34U}, .CSEKEY = 0x1234U
};
static uint8_t before[sizeof(bank)];
static jmp_buf stopped;
static unsigned trace[12], steps, stop_count, resets, feeds;
static uint32_t status_after_reset;

enum { MCU = 1, RST, TIMER, PLATFORM, TIME, GPIO, LED, CONSOLE, SHELL, WDG, READY };

static void record(unsigned step)
{
    assert(steps < sizeof(trace) / sizeof(trace[0]));
    trace[steps++] = step;
}

void Mcu_Init(McuType *obj)
{
    assert(obj == &cvm_mcu);
    obj->flashDrv.reg = &bank;
    record(MCU);
#if CONFIG_DRIVER_RST == 1
    /* Distinct previous sample proves the gate follows reset capture. */
    bank.FSTAT = status_after_reset ^ FTFC_FSTAT_FL_DONE_MASK;
#endif
}

void rst_capture_startup(void)
{
    record(RST);
    bank.FSTAT = status_after_reset;
}

void sys_timer_init(void) { record(TIMER); }
void __sys_init(void) { record(PLATFORM); }
void time_init(void) { record(TIME); }
int gpio_init(void) { record(GPIO); return 0; }
void led_init(void) { record(LED); }
void console_Init(void) { record(CONSOLE); }
void shell_Init(void) { record(SHELL); }
bool wdg_init(void) { record(WDG); return true; }
void __sys_ready(void) { record(READY); }
void wdg_service(void) { ++feeds; }
void time_isr(void) {}
void __sys_tick(void) {}
void NVIC_SystemReset(void) { ++resets; }
void host_stop(void) { ++stop_count; longjmp(stopped, 1); }

int main(int argc, char **argv)
{
    assert(argc == 2);
    status_after_reset = (uint32_t)strtoul(argv[1], NULL, 0);
    bank.FSTAT = status_after_reset;
    memcpy(before, &bank, sizeof(bank));
    if (setjmp(stopped) == 0) {
        sys_init();
    }
    assert(memcmp(&bank, before, sizeof(bank)) == 0);
    assert(resets == 0 && feeds == 0);
#ifndef TEST_HISTORICAL_SYS
    /* File-local snapshot is retained without adding a production accessor. */
    assert(startup_flash_fstat == status_after_reset);
#endif
    static const unsigned normal[] = {
        MCU,
#if CONFIG_DRIVER_RST == 1
        RST,
#endif
        TIMER, PLATFORM, TIME, GPIO, LED,
#if CONFIG_DRIVER_CONSOLE == 1
        CONSOLE,
#if CONFIG_LIB_SHELL == 1
        SHELL,
#endif
#endif
        WDG, READY
    };
    unsigned expected = sizeof(normal) / sizeof(normal[0]);
    if (stop_count != 0) {
        expected = 1U + CONFIG_DRIVER_RST;
        assert(stop_count == 1U);
    }
    assert(steps == expected && memcmp(trace, normal, steps * sizeof(trace[0])) == 0);
    const char *result = "READY";
    if (stop_count != 0U) {
        result = "STOP";
    }
    printf("%s steps=%u status=%08lx\n", result, steps,
           (unsigned long)status_after_reset);
    return 0;
}
