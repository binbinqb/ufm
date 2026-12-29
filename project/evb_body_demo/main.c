/**
 * @file    main.c
 * @brief   Run the body demo on the bare-metal EVB foreground clock.
 * @details Application entry: sys_init -> body_demo_init; each pass drains RX,
 *          samples the board, decides outputs, publishes them, then services TX.
 * @par File type
 * Product foreground implementation.
 * @author  binbina <qingbinjia@qq.com>
 * @date    2026-12-25
 */
#include "body_demo.h"
#include "app_signals.h"
#include "board_cfg.h"
#include "board_io.h"
#include "body_app.h"
#include "comm.h"
#include "demo_signals.h"
#include "ulp/sys.h"

static uint32_t last_ms;
static bool connected;

void body_demo_init(void)
{
    last_ms = time_now_ms();
    board_io_init(last_ms);
    body_app_init();
    app_signal_init();
    comm_reset();
    connected = false;
#if CONFIG_CAN_MANAGED == 1
    connected = comm_init();
#else
    if (evb_can_init(3U) == 0)
        connected = comm_init();
#endif
    last_ms = time_now_ms();
}

void body_demo_run(uint32_t now_ms)
{
    const body_state_t *state = NULL;
    uint32_t elapsed_ms = now_ms - last_ms;

    last_ms = now_ms;
    app_signal_tick(now_ms);
    if (connected)
        comm_rx_run(now_ms, elapsed_ms);

    /* RX -> decision -> physical write -> publish -> TX. Zero-tick passes
     * still drain both queues and preserve observed link/permission gaps. */
#if CONFIG_CAN_MANAGED == 1
    if (elapsed_ms != 0U) {
        board_io_sample(now_ms);
        state = body_app_step(now_ms);
    }
    unsigned groups = comm_finalize(now_ms);
    if (groups != 0U)
        state = body_app_finalize_remote(groups);
    if (state != NULL) {
        board_io_apply(state->level, state->duty, now_ms);
        if (elapsed_ms != 0U)
            body_events_publish(now_ms);
        demo_publish(state, board_io_state(), now_ms);
    }
#else
    if (elapsed_ms != 0U) {
        board_io_sample(now_ms);
        state = body_app_step(now_ms);
        board_io_apply(state->level, state->duty, now_ms);
        body_events_publish(now_ms);
        demo_publish(state, board_io_state(), now_ms);
    }
#endif
    if (!connected)
        return;

    comm_tx_run(elapsed_ms);
    if (state != NULL) {
        /* The old period owns the interval just consumed. Start the next
         * interval at the new rate; this affects telemetry, not control. */
        uint32_t period_ms = APP_BUTTON_STATE_BASE_PERIOD_MS;
        if (state->mode == RTE_SELECTED_MODE_REMOTE)
            period_ms = APP_BUTTON_STATE_ALT_PERIOD_MS;
        (void)app_signal_set_button_state_period(period_ms);
    }
}

int main(void)
{
    sys_init();
    body_demo_init();
    for (;;) {
        sys_update();
        body_demo_run(time_now_ms());
        sys_feed();
    }
}
