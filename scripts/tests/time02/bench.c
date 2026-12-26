/**
 * @file bench.c
 * @brief Compare software timer workloads with a controlled millisecond clock.
 * @author binbina
 * @date 2026-12-26
 * @version V0.1.0
 */
#include <assert.h>
#include "ulp/sys.h"

uint32_t mask;
static uint32_t now;
static unsigned trace[32];
static unsigned called;
static unsigned ids[32];

time_t time_get(int32_t ms)
{
    uint32_t deadline = now + (uint32_t)ms;
    if (!deadline)
        return 1;
    return deadline;
}

int32_t time_left(time_t deadline)
{
    return (int32_t)((uint32_t)deadline - now);
}

static int record(const void *arg)
{
    assert(mask == 0 && called < 32);
    trace[called++] = *(const unsigned *)arg;
    return 0;
}

static void schedule(unsigned count, bool equal)
{
    for (unsigned i = 0; i < count; ++i) {
        int delay = 32 - (int)i;
        if (now > UINT32_MAX - 32 && delay > 16)
            ++delay;  /* Skip reserved deadline zero during the wrap test. */
        if (equal)
            delay = 10;
        assert(sys_alarm_ex(delay, record, &ids[i]) == 0);
    }
}

#if TIME03_ARRAY
static unsigned mode;

static int second(void)
{
    return record(&ids[1]);
}

static int first(void)
{
    record(&ids[0]);
    if (mode != 1)
        sys_alarm_cancel(second);
    if (mode != 0)
        assert(sys_alarm_ex(0, second, NULL) == 0);
    sys_timer_update();
    assert(called == 1);
    return 0;
}

static void check_pending(void)
{
    for (mode = 0; mode < 3; ++mode) {
        sys_timer_init();
        called = 0;
        /* Free a lower slot before registering the second callback again. */
        assert(sys_alarm_ex(1, second, NULL) == 0);
        assert(sys_alarm_ex(1, first, NULL) == 0);
        sys_alarm_cancel(second);
        assert(sys_alarm_ex(1, second, NULL) == 0);
        ++now;
        sys_timer_update();
        assert(called == 1 && trace[0] == 0);
        sys_timer_update();
        if (mode == 0)
            assert(called == 1);
        else
            assert(called == 2 && trace[1] == 1);
    }
}
#endif

int main(void)
{
    for (unsigned i = 0; i < 32; ++i)
        ids[i] = i;
    /* Deadline zero is reserved by the legacy API. */
    now = UINT32_MAX;
    sys_timer_init();
    assert(sys_alarm_ex(1, record, &ids[0]) == 0);
    assert(sys_timer_ms_left_min() == 2);
    now = 0;
    sys_timer_update();
    assert(called == 0);
    now = 1;
    sys_timer_update();
    assert(called == 1);
    called = 0;
    now = UINT32_MAX - 16;
    sys_timer_init();
    schedule(32, false);
    now += 34;
    sys_timer_update();
    assert(called == 32);
    for (unsigned i = 0; i < 32; ++i)
        assert(trace[i] == 31 - i);
    now = 100;
    called = 0;
    sys_timer_init();
    schedule(8, true);
    now += 10;
    sys_timer_update();
    assert(called == 8);
    printf("tie");
    unsigned seen = 0;
    for (unsigned i = 0; i < called; ++i) {
        assert(trace[i] < 8);
#if TIME03_ARRAY
        assert(trace[i] == i);
#endif
        seen |= 1U << trace[i];
        printf(" %u", trace[i]);
    }
    assert(seen == 0xff);
    puts("");

#if TIME03_ARRAY
    check_pending();
#endif
    const unsigned loads[] = {0, 1, 8, 32};
    for (unsigned i = 0; i < 4; ++i) {
        sys_timer_init();
        schedule(loads[i], false);
        sys_timer_update();
        clock_t start = clock();
        for (unsigned j = 0; j < 200000; ++j)
            sys_timer_update();
        clock_t elapsed = clock() - start;
        printf("idle%u %.1f\n", loads[i], 1e9 * elapsed / CLOCKS_PER_SEC / 200000);
        if (!loads[i])
            continue;
        start = clock();
        for (unsigned j = 0; j < 200000; ++j)
            assert(sys_timer_ms_left_min() == (int)(33 - loads[i]));
        elapsed = clock() - start;
        printf("minimum%u %.1f\n", loads[i], 1e9 * elapsed / CLOCKS_PER_SEC / 200000);
        start = clock();
        for (unsigned j = 0; j < 10000; ++j) {
            called = 0;
            schedule(loads[i], false);
            now += 40;
            sys_timer_update();
            assert(called == loads[i]);
        }
        elapsed = clock() - start;
        printf("batch%u %.1f\n", loads[i], 1e9 * elapsed / CLOCKS_PER_SEC / 10000);
    }
    return 0;
}
