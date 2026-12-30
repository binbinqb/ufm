/**
 * @file test_boot_timing.c
 * @brief Model deadline and progress fallbacks even if masked SysTick loses all elapsed time.
 * @author binbina <qingbinjia@qq.com>
 */
#include "../src/upgrade/boot_timing.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    unsigned work = 0U;
    unsigned sent = 0U;
    unsigned greatest_gap_ms = 0U;
    unsigned gap_ms = 0U;
    unsigned step;
    for (step = 0U; step < 447U; ++step) {
        ++work;
        gap_ms += 20U; /* Hypothetical sector wall time. Not a silicon measurement. */
        if (boot_pending_due(0U, 0U, work, true)) {
            if (gap_ms > greatest_gap_ms) {
                greatest_gap_ms = gap_ms;
            }
            gap_ms = 0U;
            work = 0U;
            ++sent;
        }
    }
    assert(sent == 111U && greatest_gap_ms == 80U);
    assert(!boot_pending_due(0U, 0U, 31U, false));
    assert(boot_pending_due(0U, 0U, 32U, false));
    assert(!boot_pending_due(12U, UINT32_MAX - 986U, 1U, false));
    assert(boot_pending_due(12U, UINT32_MAX - 987U, 1U, false));
    puts("447 sectors, zero retained ticks: 111 interim replies; 32-step verify and tick wrap passed.");
    return 0;
}
