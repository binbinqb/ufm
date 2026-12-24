/**
 * @file turn_lamp_tick.c
 * @brief Exercise the actual TurnLamp loop at startup and across tick wrap.
 */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#define main turn_lamp_main
#include "main.c"
#undef main

struct tick_regs host_tick;
struct host_mcu cvm_mcu;
static bool wrap;
static unsigned round_no, controls;
static uint32_t expected_ms, expected_elapsed;

void sys_init(void)
{
    time_init();
    if (wrap)
        time_on_sync(-1);
}

void sys_update(void)
{
    ++round_no;
    if (round_no == 2) {
        expected_elapsed = 0; /* Same tick: RX/TX run, but controls must not. */
    } else {
        expected_elapsed = 1;
        time_isr();
    }
    expected_ms = time_now_ms();
}

void hsd_init(void) {}
void app_signal_init(void) {}
int evb_can_init(unsigned required_ports) { assert(required_ports == 1U); return 0; }
bool comm_init(void) { return true; }
void comm_rx_run(uint32_t elapsed) { assert(elapsed == expected_elapsed); }
void comm_tx_run(uint32_t elapsed) { assert(elapsed == expected_elapsed); }
void hsd_update(uint32_t now) { assert(now == expected_ms); ++controls; }
request_t button_step(uint32_t now, int s2, int s3, int s4)
{
    assert(now == expected_ms && !s2 && !s3 && !s4);
    return NO_REQUEST;
}
void turn_step(uint32_t now, request_t request) { assert(now == expected_ms && request == NO_REQUEST); }
void lamp_signals_publish(void) {}
void sys_feed(void)
{
    if (round_no == 3) {
        assert(controls == 2);
        exit(0);
    }
    assert(controls == 1);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    wrap = strcmp(argv[1], "wrap") == 0;
    return turn_lamp_main();
}
