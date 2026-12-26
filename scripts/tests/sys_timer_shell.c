/**
 * @file sys_timer_shell.c
 * @brief Exercise timer diagnostics with a simulated interrupt during output.
 * @author binbina
 * @date 2026-12-26
 * @version V1.0.0
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int capture(const char *fmt, ...);
#define printf capture
#include "../../src/lib/sys/sys_timer.c"
#undef printf

uint32_t mask;
static int now = 100;
static char log_text[4096];
static size_t written;
static int inject;

time_t time_get(int32_t ms) { return now + ms; }
int32_t time_left(time_t deadline) { return deadline - now; }
static int first(void) { return 0; }
static int second(void) { return 0; }

static int capture(const char *fmt, ...)
{
    assert(mask == 0);
    if (inject) {
        inject = 0;
        now += 7;
        sys_alarm_cancel(first);
        sys_alarm_cancel(second);
        assert(sys_alarm(99, first) == 0);

        /* A second console must not overwrite the snapshot being printed. */
        char *nested[] = {"stimer", "sort"};
        assert(cmd_stimer_func(2, nested) < 0);
        nested[1] = "list";
        assert(cmd_stimer_func(2, nested) < 0);
        nested[1] = "info";
        assert(cmd_stimer_func(2, nested) < 0);
        assert(written == 0);
    }
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(log_text + written, sizeof(log_text) - written, fmt, args);
    va_end(args);
    assert(n >= 0 && (size_t)n < sizeof(log_text) - written);
    written += (size_t)n;
    return n;
}

static void run(char *name)
{
    char *args[] = {"stimer", name};
    written = 0;
    assert(cmd_stimer_func(2, args) == 0);
    assert(mask == 0);
}

int main(void)
{
    sys_timer_init();
    run("sort");
    assert(strcmp(log_text, "total = 0\n") == 0);
    assert(sys_alarm(20, first) == 0);
    assert(sys_alarm(10, second) == 0);
    inject = 1;
    run("sort");
    assert(strstr(log_text, "'seq':00, 'idx':01"));
    assert(strstr(log_text, "'ms':00000020"));
    assert(strstr(log_text, "total = 2\n"));
    char filter[32];
    snprintf(filter, sizeof(filter), "%lx", (unsigned long)(uintptr_t)second);
    char *query[] = {"stimer", "list", filter};
    written = 0;
    assert(cmd_stimer_func(3, query) == 0);
    assert(strcmp(log_text, "total = 0\n") == 0);
    run("info");
    assert(strstr(log_text, "'used':1"));
    sys_timer_init();
    assert(sys_alarm(20, first) == 0);
    assert(sys_alarm(10, second) == 0);
    inject = 1;
    run("list");
    assert(strstr(log_text, "total = 2\n"));
    sys_timer_init();
    int args[32];
    for (int i = 0; i < 32; ++i)
        assert(sys_alarm_ex(32 - i, first, &args[i]) == 0);
    assert(sizeof(timer_rows) == 512);
    run("sort");
    assert(strstr(log_text, "'seq':31, 'idx':00"));
    assert(strstr(log_text, "total = 32\n"));
    return 0;
}
