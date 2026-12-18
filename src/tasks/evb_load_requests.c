#include "evb_load_requests.h"
#include "app_signals.h"

/* Produce logical requests only. Physical switching and protection belong
 * to the load controller. The three blink requests share a common phase. */
void evb_load_requests_run(bcm_lamp_t *lamp, uint32_t now_ms, bool s2_pressed)
{
    app_outputs_enabled_t master;
    app_tester_authority_t authority;
    uint32_t period, on_ms;
    bool enabled = app_signal_read_outputs_enabled(&master, 0)
        && master == APP_OUTPUTS_ENABLED_ON
        && app_signal_read_tester_authority(&authority, 0)
        && authority == APP_TESTER_AUTHORITY_TESTER;
    bool blink = app_signal_read_blink_period_ms(&period, 0)
        && app_signal_read_blink_on_ms(&on_ms, 0)
        && period >= 2 && on_ms < period && now_ms % period < on_ms;

    app_load0_request_t req0;
    const bool remote_on = enabled && app_signal_read_load0_request(&req0, 0)
        && (req0 == APP_LOAD0_REQUEST_ON || (req0 == APP_LOAD0_REQUEST_BLINK && blink));
    app_signal_write_load0_enable(bcm_lamp_step(lamp, now_ms, s2_pressed, remote_on));

    app_load1_request_t req1;
    app_signal_write_load1_enable(enabled && app_signal_read_load1_request(&req1, 0)
        && (req1 == APP_LOAD1_REQUEST_ON || (req1 == APP_LOAD1_REQUEST_BLINK && blink)));

    app_load2_request_t req2;
    app_signal_write_load2_enable(enabled && app_signal_read_load2_request(&req2, 0)
        && (req2 == APP_LOAD2_REQUEST_ON || (req2 == APP_LOAD2_REQUEST_BLINK && blink)));
}
