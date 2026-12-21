#include "evb_load_requests.h"
#include "app_signals.h"
#include <stddef.h>

/* 三路共用同一个闪烁相位。授权失效时，S2 仍能控制负载 0。 */
evb_load_outputs_t load_requests_run(bcm_lamp_t *lamp, uint32_t now_ms, bool s2_pressed)
{
    evb_load_outputs_t outputs = {0};
    app_outputs_enabled_t master;
    app_tester_authority_t authority;
    bool enabled = app_signal_read_outputs_enabled(&master, NULL)
        && master == APP_OUTPUTS_ENABLED_ON
        && app_signal_read_tester_authority(&authority, NULL)
        && authority == APP_TESTER_AUTHORITY_TESTER;

    if (enabled)
    {
        uint32_t period, on_ms;
        bool blink = app_signal_read_blink_period_ms(&period, NULL)
            && app_signal_read_blink_on_ms(&on_ms, NULL)
            && period >= 2 && on_ms < period && now_ms % period < on_ms;

        app_load0_request_t req0;
        if (app_signal_read_load0_request(&req0, NULL))
            outputs.load0 = req0 == APP_LOAD0_REQUEST_ON || (req0 == APP_LOAD0_REQUEST_BLINK && blink);

        app_load1_request_t req1;
        if (app_signal_read_load1_request(&req1, NULL))
            outputs.load1 = req1 == APP_LOAD1_REQUEST_ON || (req1 == APP_LOAD1_REQUEST_BLINK && blink);

        app_load2_request_t req2;
        if (app_signal_read_load2_request(&req2, NULL))
            outputs.load2 = req2 == APP_LOAD2_REQUEST_ON || (req2 == APP_LOAD2_REQUEST_BLINK && blink);
    }

    outputs.load0 = bcm_lamp_step(lamp, now_ms, s2_pressed, outputs.load0);
    return outputs;
}
